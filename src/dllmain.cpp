#include "config.hpp"
#include "physics_solver.hpp"
#include <MinHook.h>
#include <Windows.h>
#include <filesystem>
#include <fstream>

PhysicsSolver g_solver;
std::filesystem::path g_ini_path;
std::filesystem::path g_log_path;

bool InstallOpenGLHooks();

namespace {

DWORD WINAPI InitThread(LPVOID param) {
    HMODULE self = static_cast<HMODULE>(param);
    const auto dir = GetDllDirectory(self);
    g_ini_path = dir / "trm_physics.ini";
    g_log_path = dir / "trm_physics_hook.log";

    {
        std::ofstream clear_log(g_log_path, std::ios::trunc);
        clear_log << "[TRM_Hook] Initializing...\n";
    }

    g_solver.SetConfig(LoadPhysicsConfig(g_ini_path));

    if (MH_Initialize() == MH_OK) {
        if (InstallOpenGLHooks()) {
            std::ofstream out(g_log_path, std::ios::app);
            out << "[TRM_Hook] OpenGL WGL hooks active. INI=" << g_ini_path.string() << "\n";
        }
    }
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        HANDLE th = CreateThread(nullptr, 0, InitThread, hModule, 0, nullptr);
        if (th) CloseHandle(th);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
    }
    return TRUE;
}
