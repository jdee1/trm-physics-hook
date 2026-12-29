#include "physics_solver.hpp"
#include <Windows.h>
#include <guiddef.h>
#include <atomic>
#include <mutex>

extern PhysicsSolver g_solver;

#ifndef XINPUT_GAMEPAD_X
#define XINPUT_GAMEPAD_X 0x4000
#endif

struct XINPUT_GAMEPAD {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
};

struct XINPUT_STATE {
    DWORD dwPacketNumber;
    XINPUT_GAMEPAD Gamepad;
};

struct XINPUT_VIBRATION {
    WORD wLeftMotorSpeed;
    WORD wRightMotorSpeed;
};

struct XINPUT_CAPABILITIES {
    BYTE Type;
    BYTE SubType;
    WORD Flags;
    XINPUT_GAMEPAD Gamepad;
    XINPUT_VIBRATION Vibration;
};

struct XINPUT_BATTERY_INFORMATION {
    BYTE BatteryType;
    BYTE BatteryLevel;
};

struct XINPUT_KEYSTROKE {
    WORD VirtualKey;
    WCHAR Unicode;
    WORD Flags;
    BYTE UserIndex;
    BYTE HidCode;
};

namespace {

HMODULE g_real_xinput = nullptr;
std::once_flag g_xinput_once;
std::atomic<WORD> g_prev_buttons{0};

using FnXInputEnable = void(WINAPI*)(BOOL);
using FnXInputGetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using FnXInputSetState = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);
using FnXInputGetCaps = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);
using FnXInputGetDSound = DWORD(WINAPI*)(DWORD, GUID*, GUID*);
using FnXInputGetBattery = DWORD(WINAPI*)(DWORD, BYTE, XINPUT_BATTERY_INFORMATION*);
using FnXInputGetKeystroke = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_KEYSTROKE*);
using FnXInputGetStateEx = DWORD(WINAPI*)(DWORD, void*);
using FnXInputWaitGuide = DWORD(WINAPI*)(DWORD, DWORD, LPOVERLAPPED);
using FnXInputCancelGuide = DWORD(WINAPI*)(DWORD);
using FnXInputPowerOff = DWORD(WINAPI*)(DWORD);

FnXInputEnable pEnable = nullptr;
FnXInputGetState pGetState = nullptr;
FnXInputSetState pSetState = nullptr;
FnXInputGetCaps pGetCaps = nullptr;
FnXInputGetDSound pGetDSound = nullptr;
FnXInputGetBattery pGetBattery = nullptr;
FnXInputGetKeystroke pGetKeystroke = nullptr;
FnXInputGetStateEx pGetStateEx = nullptr;
FnXInputWaitGuide pWaitGuide = nullptr;
FnXInputCancelGuide pCancelGuide = nullptr;
FnXInputPowerOff pPowerOff = nullptr;

void EnsureRealXInputLoaded() {
    std::call_once(g_xinput_once, []() {
        wchar_t sys_dir[MAX_PATH]{};
        GetSystemDirectoryW(sys_dir, MAX_PATH);
        std::wstring path = std::wstring(sys_dir) + L"\\xinput1_3.dll";
        g_real_xinput = LoadLibraryW(path.c_str());
        if (!g_real_xinput) {
            std::wstring fallback = std::wstring(sys_dir) + L"\\xinput1_4.dll";
            g_real_xinput = LoadLibraryW(fallback.c_str());
        }
        if (!g_real_xinput) return;

        pEnable = reinterpret_cast<FnXInputEnable>(GetProcAddress(g_real_xinput, "XInputEnable"));
        pGetState = reinterpret_cast<FnXInputGetState>(GetProcAddress(g_real_xinput, "XInputGetState"));
        pSetState = reinterpret_cast<FnXInputSetState>(GetProcAddress(g_real_xinput, "XInputSetState"));
        pGetCaps = reinterpret_cast<FnXInputGetCaps>(GetProcAddress(g_real_xinput, "XInputGetCapabilities"));
        pGetDSound = reinterpret_cast<FnXInputGetDSound>(GetProcAddress(g_real_xinput, "XInputGetDSoundAudioDeviceGuids"));
        pGetBattery = reinterpret_cast<FnXInputGetBattery>(GetProcAddress(g_real_xinput, "XInputGetBatteryInformation"));
        pGetKeystroke = reinterpret_cast<FnXInputGetKeystroke>(GetProcAddress(g_real_xinput, "XInputGetKeystroke"));

        pGetStateEx = reinterpret_cast<FnXInputGetStateEx>(GetProcAddress(g_real_xinput, MAKEINTRESOURCEA(100)));
        pWaitGuide = reinterpret_cast<FnXInputWaitGuide>(GetProcAddress(g_real_xinput, MAKEINTRESOURCEA(101)));
        pCancelGuide = reinterpret_cast<FnXInputCancelGuide>(GetProcAddress(g_real_xinput, MAKEINTRESOURCEA(102)));
        pPowerOff = reinterpret_cast<FnXInputPowerOff>(GetProcAddress(g_real_xinput, MAKEINTRESOURCEA(103)));
    });
}

void InspectPadImpulses(DWORD user_index, WORD buttons) {
    if (user_index != 0) return;
    const WORD prev = g_prev_buttons.exchange(buttons);
    const WORD pressed = static_cast<WORD>(buttons & ~prev);
    if (pressed & XINPUT_GAMEPAD_X) {
        const auto cfg = g_solver.GetConfig();
        g_solver.AddImpulse({0.0f, -cfg.jump_impulse, 0.0f});
    }
}

} // namespace

extern "C" {

void WINAPI XInputEnable(BOOL enable) {
    EnsureRealXInputLoaded();
    if (pEnable) pEnable(enable);
}

DWORD WINAPI XInputGetState(DWORD dwUserIndex, XINPUT_STATE* pState) {
    EnsureRealXInputLoaded();
    if (!pGetState) return ERROR_DEVICE_NOT_CONNECTED;
    DWORD rc = pGetState(dwUserIndex, pState);
    if (rc == ERROR_SUCCESS && pState) InspectPadImpulses(dwUserIndex, pState->Gamepad.wButtons);
    return rc;
}

DWORD WINAPI XInputSetState(DWORD dwUserIndex, XINPUT_VIBRATION* pVibration) {
    EnsureRealXInputLoaded();
    return pSetState ? pSetState(dwUserIndex, pVibration) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetCapabilities(DWORD dwUserIndex, DWORD dwFlags, XINPUT_CAPABILITIES* pCaps) {
    EnsureRealXInputLoaded();
    return pGetCaps ? pGetCaps(dwUserIndex, dwFlags, pCaps) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetDSoundAudioDeviceGuids(DWORD dwUserIndex, GUID* pRender, GUID* pCapture) {
    EnsureRealXInputLoaded();
    return pGetDSound ? pGetDSound(dwUserIndex, pRender, pCapture) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetBatteryInformation(DWORD dwUserIndex, BYTE devType, XINPUT_BATTERY_INFORMATION* pBattery) {
    EnsureRealXInputLoaded();
    return pGetBattery ? pGetBattery(dwUserIndex, devType, pBattery) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetKeystroke(DWORD dwUserIndex, DWORD dwReserved, XINPUT_KEYSTROKE* pKeystroke) {
    EnsureRealXInputLoaded();
    return pGetKeystroke ? pGetKeystroke(dwUserIndex, dwReserved, pKeystroke) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetStateEx(DWORD dwUserIndex, void* pState) {
    EnsureRealXInputLoaded();
    if (!pGetStateEx) return ERROR_DEVICE_NOT_CONNECTED;
    DWORD rc = pGetStateEx(dwUserIndex, pState);
    if (rc == ERROR_SUCCESS && pState) {
        InspectPadImpulses(dwUserIndex, reinterpret_cast<XINPUT_STATE*>(pState)->Gamepad.wButtons);
    }
    return rc;
}

DWORD WINAPI XInputWaitForGuideButton(DWORD dwUserIndex, DWORD dwFlag, LPOVERLAPPED pOverlapped) {
    EnsureRealXInputLoaded();
    return pWaitGuide ? pWaitGuide(dwUserIndex, dwFlag, pOverlapped) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputCancelGuideButtonWait(DWORD dwUserIndex) {
    EnsureRealXInputLoaded();
    return pCancelGuide ? pCancelGuide(dwUserIndex) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputPowerOffController(DWORD dwUserIndex) {
    EnsureRealXInputLoaded();
    return pPowerOff ? pPowerOff(dwUserIndex) : ERROR_DEVICE_NOT_CONNECTED;
}

} // extern "C"
