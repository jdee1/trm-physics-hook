#pragma once

#include <Windows.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>

struct PhysicsConfig {
    float stiffness = 65.0f;
    float damping = 7.5f;
    float mass = 1.0f;
    float gravity_bias = -0.02f;
    float max_displacement = 0.15f;
    float inertia_scale = 1.0f;
    float jump_impulse = 1.5f;
    int mask_channel = 0;

    bool log_shaders_only = true;
    std::string shader_match_substring = "";
    std::string mask_attribute_expr = "v_color";
    std::string position_var = "gl_Position";
    int reload_vk = VK_F9;
    int test_jump_vk = VK_F10;
    int test_land_vk = VK_F11;
};

inline std::filesystem::path GetDllDirectory(HMODULE mod) {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(mod, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path();
}

inline float ReadIniFloat(const std::string& path, const char* sec, const char* key, float def_val) {
    char buf[64]{};
    GetPrivateProfileStringA(sec, key, "", buf, sizeof(buf), path.c_str());
    if (buf[0] == '\0') return def_val;
    char* end = nullptr;
    float val = std::strtof(buf, &end);
    return (end != buf) ? val : def_val;
}

inline int ReadIniInt(const std::string& path, const char* sec, const char* key, int def_val) {
    return static_cast<int>(GetPrivateProfileIntA(sec, key, def_val, path.c_str()));
}

inline std::string ReadIniString(const std::string& path, const char* sec, const char* key, const char* def_val) {
    char buf[512]{};
    GetPrivateProfileStringA(sec, key, def_val, buf, sizeof(buf), path.c_str());
    return std::string(buf);
}

inline PhysicsConfig LoadPhysicsConfig(const std::filesystem::path& ini_path) {
    PhysicsConfig cfg;
    const std::string p = ini_path.string();

    cfg.stiffness = std::max(1.0f, ReadIniFloat(p, "TRM_Physics", "Stiffness", cfg.stiffness));
    cfg.damping = std::max(0.0f, ReadIniFloat(p, "TRM_Physics", "Damping", cfg.damping));
    cfg.mass = std::max(0.05f, ReadIniFloat(p, "TRM_Physics", "Mass", cfg.mass));
    cfg.gravity_bias = ReadIniFloat(p, "TRM_Physics", "GravityBias", cfg.gravity_bias);
    cfg.max_displacement = std::max(0.001f, ReadIniFloat(p, "TRM_Physics", "MaxDisplacement", cfg.max_displacement));
    cfg.inertia_scale = std::max(0.0f, ReadIniFloat(p, "TRM_Physics", "InertiaScale", cfg.inertia_scale));
    cfg.jump_impulse = ReadIniFloat(p, "TRM_Physics", "JumpImpulse", cfg.jump_impulse);
    cfg.mask_channel = std::clamp(ReadIniInt(p, "TRM_Physics", "MaskChannel", cfg.mask_channel), 0, 3);

    cfg.log_shaders_only = ReadIniInt(p, "Hook", "LogShadersOnly", 1) != 0;
    cfg.shader_match_substring = ReadIniString(p, "Hook", "ShaderMatchSubstring", "");
    cfg.mask_attribute_expr = ReadIniString(p, "Hook", "MaskAttributeExpr", "v_color");
    cfg.position_var = ReadIniString(p, "Hook", "PositionVar", "gl_Position");
    cfg.reload_vk = ReadIniInt(p, "Hook", "ReloadVK", VK_F9);
    cfg.test_jump_vk = ReadIniInt(p, "Hook", "TestJumpVK", VK_F10);
    cfg.test_land_vk = ReadIniInt(p, "Hook", "TestLandVK", VK_F11);

    return cfg;
}
