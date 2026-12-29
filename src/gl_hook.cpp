#include "config.hpp"
#include "physics_solver.hpp"
#include <MinHook.h>
#include <Windows.h>
#include <gl/GL.h>
#include <atomic>
#include <cstddef>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>

using GLchar = char;

#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_SHADER_TYPE
#define GL_SHADER_TYPE 0x8B4F
#endif

extern PhysicsSolver g_solver;
extern std::filesystem::path g_ini_path;
extern std::filesystem::path g_log_path;

namespace {

std::mutex g_log_mtx;
std::mutex g_prog_mtx;
std::unordered_map<GLuint, GLint> g_disp_uniform_cache;
std::atomic<bool> g_gl_procs_hooked{false};
LARGE_INTEGER g_qpc_freq{};
LARGE_INTEGER g_qpc_prev{};

using FnWglMakeCurrent = BOOL(WINAPI*)(HDC, HGLRC);
using FnWglSwapBuffers = BOOL(WINAPI*)(HDC);
using FnGlShaderSource = void(APIENTRY*)(GLuint, GLsizei, const GLchar* const*, const GLint*);
using FnGlUseProgram = void(APIENTRY*)(GLuint);
using FnGlDeleteProgram = void(APIENTRY*)(GLuint);
using FnGlGetShaderiv = void(APIENTRY*)(GLuint, GLenum, GLint*);
using FnGlGetUniformLocation = GLint(APIENTRY*)(GLuint, const GLchar*);
using FnGlUniform3f = void(APIENTRY*)(GLint, GLfloat, GLfloat, GLfloat);

FnWglMakeCurrent o_wglMakeCurrent = nullptr;
FnWglSwapBuffers o_wglSwapBuffers = nullptr;
FnGlShaderSource o_glShaderSource = nullptr;
FnGlUseProgram o_glUseProgram = nullptr;
FnGlDeleteProgram o_glDeleteProgram = nullptr;
FnGlGetShaderiv p_glGetShaderiv = nullptr;
FnGlGetUniformLocation p_glGetUniformLocation = nullptr;
FnGlUniform3f p_glUniform3f = nullptr;

void LogMsg(const std::string& msg) {
    std::scoped_lock lk(g_log_mtx);
    std::ofstream out(g_log_path, std::ios::app);
    if (out) out << msg << "\n";
}

std::string ChannelSuffix(int ch) {
    switch (ch) {
        case 0: return ".r";
        case 1: return ".g";
        case 2: return ".b";
        default: return ".a";
    }
}

std::string InjectPhysicsIntoVertexShader(const std::string& src, const PhysicsConfig& cfg) {
    if (cfg.shader_match_substring.empty()) return src;
    if (src.find(cfg.shader_match_substring) == std::string::npos) return src;
    if (src.find("u_TRMPhysicsDisp") != std::string::npos) return src;

    const std::string mask_expr =
        (cfg.mask_attribute_expr.find('.') == std::string::npos)
            ? (cfg.mask_attribute_expr + ChannelSuffix(cfg.mask_channel))
            : cfg.mask_attribute_expr;

    std::string patched = src;
    const size_t ver_pos = patched.find("#version");
    size_t insert_pos = 0;
    if (ver_pos != std::string::npos) {
        const size_t eol = patched.find('\n', ver_pos);
        if (eol != std::string::npos) insert_pos = eol + 1;
    }
    patched.insert(insert_pos, "uniform vec3 u_TRMPhysicsDisp;\n");

    const std::string assign_token = cfg.position_var + " =";
    const size_t pos_assign = patched.rfind(assign_token);
    if (pos_assign == std::string::npos) return src;

    const size_t stmt_end = patched.find(';', pos_assign);
    if (stmt_end == std::string::npos) return src;

    const std::string offset_stmt =
        "\n    " + cfg.position_var + ".xyz += u_TRMPhysicsDisp * clamp(" + mask_expr + ", 0.0, 1.0);\n";
    patched.insert(stmt_end + 1, offset_stmt);
    return patched;
}

void APIENTRY Hook_glShaderSource(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length) {
    GLint shader_type = 0;
    if (p_glGetShaderiv) p_glGetShaderiv(shader, GL_SHADER_TYPE, &shader_type);

    if (shader_type == GL_VERTEX_SHADER && string && count > 0) {
        std::string combined;
        for (GLsizei i = 0; i < count; ++i) {
            if (!string[i]) continue;
            if (length && length[i] >= 0) {
                combined.append(string[i], static_cast<size_t>(length[i]));
            } else {
                combined.append(string[i]);
            }
        }

        const auto cfg = g_solver.GetConfig();
        if (cfg.log_shaders_only) {
            LogMsg("=== VERTEX SHADER #" + std::to_string(shader) + " ===");
            LogMsg(combined);
        } else {
            const std::string modified = InjectPhysicsIntoVertexShader(combined, cfg);
            if (modified != combined) {
                LogMsg("[TRM_Hook] Injected u_TRMPhysicsDisp into shader #" + std::to_string(shader));
                const GLchar* ptr = modified.c_str();
                const GLint len = static_cast<GLint>(modified.size());
                o_glShaderSource(shader, 1, &ptr, &len);
                return;
            }
        }
    }

    o_glShaderSource(shader, count, string, length);
}

void APIENTRY Hook_glUseProgram(GLuint program) {
    o_glUseProgram(program);
    if (program == 0 || !p_glGetUniformLocation || !p_glUniform3f) return;

    GLint loc = -2;
    {
        std::scoped_lock lk(g_prog_mtx);
        auto it = g_disp_uniform_cache.find(program);
        if (it != g_disp_uniform_cache.end()) loc = it->second;
    }
    if (loc == -2) {
        loc = p_glGetUniformLocation(program, "u_TRMPhysicsDisp");
        std::scoped_lock lk(g_prog_mtx);
        g_disp_uniform_cache[program] = loc;
    }
    if (loc >= 0) {
        const Vec3 d = g_solver.CurrentDisplacement();
        p_glUniform3f(loc, d.x, d.y, d.z);
    }
}

void APIENTRY Hook_glDeleteProgram(GLuint program) {
    {
        std::scoped_lock lk(g_prog_mtx);
        g_disp_uniform_cache.erase(program);
    }
    o_glDeleteProgram(program);
}

void HookContextGLProcs() {
    if (g_gl_procs_hooked.exchange(true)) return;

    auto resolve = [](const char* name) -> void* {
        void* p = reinterpret_cast<void*>(wglGetProcAddress(name));
        if (!p) {
            if (HMODULE gl = GetModuleHandleW(L"opengl32.dll")) {
                p = reinterpret_cast<void*>(GetProcAddress(gl, name));
            }
        }
        return p;
    };

    p_glGetShaderiv = reinterpret_cast<FnGlGetShaderiv>(resolve("glGetShaderiv"));
    p_glGetUniformLocation = reinterpret_cast<FnGlGetUniformLocation>(resolve("glGetUniformLocation"));
    p_glUniform3f = reinterpret_cast<FnGlUniform3f>(resolve("glUniform3f"));

    if (void* p_ss = resolve("glShaderSource")) {
        MH_CreateHook(p_ss, reinterpret_cast<void*>(Hook_glShaderSource), reinterpret_cast<void**>(&o_glShaderSource));
    }
    if (void* p_up = resolve("glUseProgram")) {
        MH_CreateHook(p_up, reinterpret_cast<void*>(Hook_glUseProgram), reinterpret_cast<void**>(&o_glUseProgram));
    }
    if (void* p_dp = resolve("glDeleteProgram")) {
        MH_CreateHook(p_dp, reinterpret_cast<void*>(Hook_glDeleteProgram), reinterpret_cast<void**>(&o_glDeleteProgram));
    }
    MH_EnableHook(MH_ALL_HOOKS);
    LogMsg("[TRM_Hook] Hooked OpenGL shader/program entry points.");
}

BOOL WINAPI Hook_wglMakeCurrent(HDC hdc, HGLRC hglrc) {
    BOOL ok = o_wglMakeCurrent(hdc, hglrc);
    if (ok && hglrc != nullptr) HookContextGLProcs();
    return ok;
}

void PollHotkeys() {
    static SHORT prev_reload = 0, prev_jump = 0, prev_land = 0;
    const auto cfg = g_solver.GetConfig();

    const SHORT r = GetAsyncKeyState(cfg.reload_vk);
    if ((r & 1) && !(prev_reload & 1)) {
        g_solver.SetConfig(LoadPhysicsConfig(g_ini_path));
        LogMsg("[TRM_Hook] Reloaded trm_physics.ini");
    }
    prev_reload = r;

    const SHORT j = GetAsyncKeyState(cfg.test_jump_vk);
    if ((j & 1) && !(prev_jump & 1)) g_solver.AddImpulse({0.0f, -cfg.jump_impulse, 0.0f});
    prev_jump = j;

    const SHORT l = GetAsyncKeyState(cfg.test_land_vk);
    if ((l & 1) && !(prev_land & 1)) g_solver.AddImpulse({0.0f, cfg.jump_impulse, 0.0f});
    prev_land = l;
}

BOOL WINAPI Hook_wglSwapBuffers(HDC hdc) {
    if (g_qpc_freq.QuadPart == 0) {
        QueryPerformanceFrequency(&g_qpc_freq);
        QueryPerformanceCounter(&g_qpc_prev);
    } else {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const float dt = static_cast<float>(now.QuadPart - g_qpc_prev.QuadPart) / static_cast<float>(g_qpc_freq.QuadPart);
        g_qpc_prev = now;
        PollHotkeys();
        g_solver.Step(dt);
    }
    return o_wglSwapBuffers(hdc);
}

} // namespace

bool InstallOpenGLHooks() {
    HMODULE gl = GetModuleHandleW(L"opengl32.dll");
    if (!gl) gl = LoadLibraryW(L"opengl32.dll");
    if (!gl) return false;

    if (void* p_mc = reinterpret_cast<void*>(GetProcAddress(gl, "wglMakeCurrent"))) {
        MH_CreateHook(p_mc, reinterpret_cast<void*>(Hook_wglMakeCurrent), reinterpret_cast<void**>(&o_wglMakeCurrent));
    }
    if (void* p_sb = reinterpret_cast<void*>(GetProcAddress(gl, "wglSwapBuffers"))) {
        MH_CreateHook(p_sb, reinterpret_cast<void*>(Hook_wglSwapBuffers), reinterpret_cast<void**>(&o_wglSwapBuffers));
    }
    return MH_EnableHook(MH_ALL_HOOKS) == MH_OK;
}
