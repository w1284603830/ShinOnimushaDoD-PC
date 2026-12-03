#include "dod_gamepad.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define SDL_MAIN_HANDLED
#include "../../../../SDL2-2.30.9/include/SDL.h"

namespace {
// Reuse the shipped SDL 2.30.9. Loading is optional so a missing dependency
// cannot prevent keyboard input or the existing raylib fallback from booting.
struct Api {
    HMODULE dll = nullptr;
#define API(name) decltype(&SDL_##name) name = nullptr
    API(SetHint); API(InitSubSystem); API(QuitSubSystem); API(GetVersion);
    API(GetError); API(PumpEvents); API(NumJoysticks); API(IsGameController);
    API(GameControllerOpen); API(GameControllerClose); API(GameControllerUpdate);
    API(GameControllerGetAttached); API(GameControllerGetButton); API(GameControllerGetAxis);
    API(GameControllerName); API(GameControllerRumble); API(GameControllerHasRumble);
    API(GameControllerEventState); API(JoystickEventState); API(GameControllerGetType);
    API(GameControllerNameForIndex); API(GameControllerTypeForIndex); API(JoystickGetDeviceInstanceID);
    API(GameControllerGetJoystick); API(JoystickInstanceID);
    API(LockJoysticks); API(UnlockJoysticks);
#undef API
} api;
struct JoystickLock {
    JoystickLock() { api.LockJoysticks(); }
    ~JoystickLock() { api.UnlockJoysticks(); }
};
// [DoD 2026-11-24] One open controller per slot, with its own motor state.
struct OpenPad {
    SDL_GameController *device = nullptr;
    SDL_JoystickID instance = -1;
    bool rumbleAvailable = false, failureLogged = false;
    uint16_t lastMotors = 0;
    uint64_t lastOutput = 0;
    int port = -1; // the guest port driving its motors
};
OpenPad pads[2];
bool attempted = false, ready = false, enabled = true;
uint64_t nextScan = 0;
std::atomic<uint64_t> request[2] = {}; // per guest port: monotonic milliseconds : large : small
std::atomic<uint64_t> combatRequest{0}; // 1P: expiry in milliseconds : large
uint64_t nowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
bool initialize() {
    if (attempted) return ready;
    attempted = true;
    wchar_t filename[32768];
    const DWORD n = GetModuleFileNameW(nullptr, filename, 32768);
    if (!n || n >= 32768) return false;
    const std::wstring exe(filename, n);
    const auto slash = exe.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return false;
    api.dll = LoadLibraryW((exe.substr(0, slash + 1) + L"SDL2.dll").c_str());
    if (!api.dll) {
        std::fprintf(stderr, "[gamepad] SDL2.dll unavailable; raylib/keyboard fallback\n");
        return false;
    }
#define LOAD(name) api.name = reinterpret_cast<decltype(api.name)>(GetProcAddress(api.dll, "SDL_" #name)); if (!api.name) return false
    LOAD(SetHint); LOAD(InitSubSystem); LOAD(QuitSubSystem); LOAD(GetVersion);
    LOAD(GetError); LOAD(PumpEvents); LOAD(NumJoysticks); LOAD(IsGameController);
    LOAD(GameControllerOpen); LOAD(GameControllerClose); LOAD(GameControllerUpdate);
    LOAD(GameControllerGetAttached); LOAD(GameControllerGetButton); LOAD(GameControllerGetAxis);
    LOAD(GameControllerName); LOAD(GameControllerRumble); LOAD(GameControllerHasRumble);
    LOAD(GameControllerEventState); LOAD(JoystickEventState); LOAD(GameControllerGetType);
    LOAD(GameControllerNameForIndex); LOAD(GameControllerTypeForIndex); LOAD(JoystickGetDeviceInstanceID);
    LOAD(GameControllerGetJoystick); LOAD(JoystickInstanceID);
    LOAD(LockJoysticks); LOAD(UnlockJoysticks);
#undef LOAD
    SDL_version version{}; api.GetVersion(&version);
    if (version.major != 2 || SDL_VERSIONNUM(version.major, version.minor, version.patch) < SDL_VERSIONNUM(2, 0, 18)) {
        std::fprintf(stderr, "[gamepad] SDL 2.0.18+ required; using fallback\n");
        return false;
    }
    api.SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    api.SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "1");
    api.SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
    // Sony Bluetooth needs enhanced reports for motor output (also used by Oni3).
    api.SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, enabled ? "1" : "0");
    api.SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, enabled ? "1" : "0");
    // SDL has no window here (raylib owns it). Focus is gated explicitly below.
    api.SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (api.InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "[gamepad] SDL init failed: %s\n", api.GetError());
        return false;
    }
    api.GameControllerEventState(SDL_IGNORE);
    api.JoystickEventState(SDL_IGNORE);
    ready = true;
    std::fprintf(stderr, "[gamepad] SDL %u.%u.%u ready; rumble=%d; controllers=%d\n",
                 version.major, version.minor, version.patch, enabled, api.NumJoysticks());
    return true;
}
void stopMotors(OpenPad &pad) {
    if (pad.device && pad.rumbleAvailable && pad.lastMotors)
        api.GameControllerRumble(pad.device, 0, 0, 0);
    pad.lastMotors = 0; pad.lastOutput = 0;
}
void closePad(int slot) {
    OpenPad &pad = pads[slot];
    if (!pad.device) return;
    stopMotors(pad);
    api.GameControllerClose(pad.device);
    pad = {};
}
void motors(OpenPad &pad, bool focused, uint64_t now) {
    if (!pad.device || !pad.rumbleAvailable) return;
    uint16_t value = 0;
    if (enabled && focused && pad.port >= 0) {
        const uint64_t r = request[pad.port].load(std::memory_order_acquire);
        const uint64_t published = r >> 16;
        const uint64_t age = now >= published ? now - published : 0;
        value = r && age < 750 ? static_cast<uint16_t>(r) : 0;
        if (pad.port == 0) {
            const uint64_t combat = combatRequest.load(std::memory_order_acquire);
            if (combat && now < (combat >> 8)) {
                const uint16_t large = static_cast<uint16_t>(combat & 255u);
                if (large > (value >> 8)) value = static_cast<uint16_t>((large << 8) | (value & 1u));
            }
        }
    }
    if (value == pad.lastMotors && (!value || now - pad.lastOutput < 100)) return;
    // Large PS2 motor: variable low frequency. Small motor: binary high frequency.
    const int result = api.GameControllerRumble(pad.device, static_cast<Uint16>((value >> 8) * 257u),
                                               (value & 1u) ? 65535u : 0u, value ? 250u : 0u);
    if (result != 0 && !pad.failureLogged) {
        pad.failureLogged = true;
        std::fprintf(stderr, "[gamepad] rumble failed: %s\n", api.GetError());
    }
    pad.lastMotors = value; pad.lastOutput = now;
}
// 1 PlayStation, 2 Xbox layout (Xbox and every XInput-style or unrecognised controller), 3 Nintendo.
int familyOfType(SDL_GameControllerType type) {
    switch (type) {
    case SDL_CONTROLLER_TYPE_PS3: case SDL_CONTROLLER_TYPE_PS4: case SDL_CONTROLLER_TYPE_PS5: return 1;
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO: case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return 3;
    default: return 2;
    }
}
int familyOf(SDL_GameController *device) { return familyOfType(api.GameControllerGetType(device)); }
SDL_JoystickID instanceOf(SDL_GameController *device) {
    return device ? api.JoystickInstanceID(api.GameControllerGetJoystick(device)) : -1;
}
bool assigned(SDL_JoystickID id) {
    return id >= 0 && (pads[0].instance == id || pads[1].instance == id);
}
void readController(SDL_GameController *device, uint8_t *data) {
    uint16_t buttons = 0xFFFFu;
    const struct { SDL_GameControllerButton button; uint16_t mask; } bindings[] = {
        {SDL_CONTROLLER_BUTTON_A,0x4000}, {SDL_CONTROLLER_BUTTON_B,0x2000},
        {SDL_CONTROLLER_BUTTON_X,0x8000}, {SDL_CONTROLLER_BUTTON_Y,0x1000},
        {SDL_CONTROLLER_BUTTON_BACK,1}, {SDL_CONTROLLER_BUTTON_START,8},
        {SDL_CONTROLLER_BUTTON_LEFTSTICK,2}, {SDL_CONTROLLER_BUTTON_RIGHTSTICK,4},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER,0x400}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,0x800},
        {SDL_CONTROLLER_BUTTON_DPAD_UP,0x10}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN,0x40},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT,0x80}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT,0x20}
    };
    for (const auto &b : bindings) if (api.GameControllerGetButton(device, b.button)) buttons &= ~b.mask;
    if (api.GameControllerGetAxis(device, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 8192) buttons &= ~0x100u;
    if (api.GameControllerGetAxis(device, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8192) buttons &= ~0x200u;
    data[2] = static_cast<uint8_t>(buttons); data[3] = static_cast<uint8_t>(buttons >> 8);
    const SDL_GameControllerAxis axes[] = {SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY,
                                          SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY};
    for (int i = 0; i < 4; ++i) {
        const int value = api.GameControllerGetAxis(device, axes[i]);
        data[4+i] = static_cast<uint8_t>((value + 32768) >> 8);
    }
}
}

void dodConfigureGamepad(bool rumbleEnabled) { enabled = rumbleEnabled; }
void dodRequestCombatRumble(uint8_t large, uint32_t durationMs) {
    if (!large || !durationMs) return;
    if (durationMs > 250) durationMs = 250;
    combatRequest.store(((nowMs() + durationMs) << 8) | large, std::memory_order_release);
}
void dodRequestPadRumble(int port, uint8_t large, uint8_t small) {
    if (port != 0 && port != 1) return;
    request[port].store((nowMs() << 16) | (uint64_t(large) << 8) | (small & 1u), std::memory_order_release);
    static const bool trace = std::getenv("DOD_PAD_TRACE") != nullptr;
    static unsigned logged = 0;
    static int previous[2] = {-1, -1};
    const int current = (int(large) << 8) | (small & 1u);
    if (trace && current != previous[port] && logged < 128) {
        ++logged; previous[port] = current;
        std::fprintf(stderr, "[gamepad] guest motors port=%d large=%u small=%u\n", port, large, small & 1u);
    }
}
bool dodGamepadBackendReady() { return ready; }
// [DoD 2026-11-24] Every attached game controller for the in-game menu: name, family and slot. Window thread.
int dodGamepadDescribe(DodGamepadInfo *out, int max) {
    if (!ready || !out || max <= 0) return 0;
    const JoystickLock lock;
    int n = 0;
    for (int i = 0, count = api.NumJoysticks(); i < count && n < max; ++i) {
        if (!api.IsGameController(i)) continue;
        DodGamepadInfo &info = out[n++];
        const char *name = api.GameControllerNameForIndex(i);
        std::snprintf(info.name, sizeof(info.name), "%s", name ? name : "?");
        info.family = familyOfType(api.GameControllerTypeForIndex(i));
        const SDL_JoystickID id = api.JoystickGetDeviceInstanceID(i);
        info.slot = id < 0 ? -1 : id == pads[0].instance ? 0 : id == pads[1].instance ? 1 : -1;
    }
    return n;
}
// [DoD 2026-11-24] Swaps the first and the second controller (1P <-> 2P when both play on controllers).
bool dodGamepadSwap() {
    if (!pads[0].device || !pads[1].device) return false;
    const JoystickLock lock;
    if (!api.GameControllerGetAttached(pads[0].device) || !api.GameControllerGetAttached(pads[1].device)) return false;
    stopMotors(pads[0]); stopMotors(pads[1]);
    std::swap(pads[0], pads[1]);
    pads[0].port = pads[1].port = -1; // the next dodUpdateGamepadRumble assigns them again
    std::fprintf(stderr, "[gamepad] swapped: slot 0 instance=%d, slot 1 instance=%d\n",
                 pads[0].instance, pads[1].instance);
    return true;
}
void dodPollGamepads(uint8_t (&data)[2][32], DodGamepadSlot (&slots)[2], bool focused) {
    slots[0] = slots[1] = {};
    if (!initialize()) return;
    api.PumpEvents();
    api.GameControllerUpdate();
    const uint64_t now = nowMs();
    const JoystickLock lock;
    // Clear both detachments before assigning any vacancies. SDL indices may be renumbered by hot-plug;
    // live handles keep their slot, and family/name never participates in ownership.
    for (int slot = 0; slot < 2; ++slot) {
        if (!pads[slot].device || api.GameControllerGetAttached(pads[slot].device)) continue;
        std::fprintf(stderr, "[gamepad] slot %d disconnected: instance=%d\n", slot, pads[slot].instance);
        closePad(slot);
        nextScan = 0;
    }
    if ((!pads[0].device || !pads[1].device) && now >= nextScan) {
        nextScan = now + 500;
        for (int i = 0, count = api.NumJoysticks(); i < count && (!pads[0].device || !pads[1].device); ++i) {
            if (!api.IsGameController(i)) continue;
            const SDL_JoystickID id = api.JoystickGetDeviceInstanceID(i);
            if (id < 0 || assigned(id)) continue;
            SDL_GameController *device = api.GameControllerOpen(i);
            if (!device) continue;
            if (instanceOf(device) != id || !api.GameControllerGetAttached(device)) {
                api.GameControllerClose(device);
                continue;
            }
            const int slot = pads[0].device ? 1 : 0;
            pads[slot] = {};
            pads[slot].device = device;
            pads[slot].instance = id;
            pads[slot].rumbleAvailable = api.GameControllerHasRumble(device) == SDL_TRUE;
            const char *name = api.GameControllerName(device);
            std::fprintf(stderr, "[gamepad] slot %d connected: instance=%d family=%d rumble=%d %s\n",
                         slot, id, familyOf(device), pads[slot].rumbleAvailable, name ? name : "?");
        }
    }
    for (int slot = 0; slot < 2; ++slot) {
        const OpenPad &open = pads[slot];
        if (!open.device) continue;
        slots[slot] = {open.instance, familyOf(open.device)};
        if (focused) readController(open.device, data[slot]);
    }
}
void dodUpdateGamepadRumble(int slot0Port, int slot1Port, bool focused) {
    if (!ready) return;
    const int ports[2] = {slot0Port, slot1Port};
    const uint64_t now = nowMs();
    for (int slot = 0; slot < 2; ++slot) {
        OpenPad &pad = pads[slot];
        if (pad.port != ports[slot]) {
            stopMotors(pad); // never replay another player's vibration on this controller
            pad.port = ports[slot];
        }
        motors(pad, focused, now);
    }
    if (!focused) {
        request[0].store(0, std::memory_order_release);
        request[1].store(0, std::memory_order_release);
        combatRequest.store(0, std::memory_order_release);
    }
}
void dodShutdownGamepad() {
    if (ready) { closePad(0); closePad(1); }
    if (ready) api.QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    ready = false;
    if (api.dll) { FreeLibrary(api.dll); api.dll = nullptr; }
}
#else
int dodGamepadDescribe(DodGamepadInfo *, int) { return 0; }
bool dodGamepadSwap() { return false; }
void dodConfigureGamepad(bool) {}
void dodRequestPadRumble(int, uint8_t, uint8_t) {}
void dodRequestCombatRumble(uint8_t, uint32_t) {}
void dodPollGamepads(uint8_t (&)[2][32], DodGamepadSlot (&slots)[2], bool) { slots[0] = slots[1] = {}; }
bool dodGamepadBackendReady() { return false; }
void dodUpdateGamepadRumble(int, int, bool) {}
void dodShutdownGamepad() {}
#endif
