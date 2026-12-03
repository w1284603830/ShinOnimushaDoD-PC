#include "runtime/ps2_pad.h"
#include "ps2_host_backend.h"
#include "dod_input_settings.h"
#include "dod_gamepad.h"
#include "dod_cheats.h"
#include "ps2_host_menu.h"
#include "gs/pcsx2gs_api.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <mutex>
#include <vector>

#if defined(_WIN32)
// [DoD] Only this from user32 (windows.h clashes with raylib's names).
extern "C" __declspec(dllimport) int __stdcall PostMessageW(void *window, unsigned int message, unsigned long long wparam,
                                                              long long lparam);
#endif

// [DoD] Host time (GetTime) when the game started a new game, set by the runner's 0x360810 hook in automated tests;
// -1 before (DOD_TEST_AUTOSTART, below).
std::atomic<double> g_dodTestNewGameAt{-1.0};
std::atomic<uint8_t *> g_dodTestRdram{nullptr}; // [DoD] set by the runner: DOD_PAD_SCRIPT_FRAMES reads the game's counter

// [DoD 2026-11-24] Two players (from the Ultraman port's dual input): SIO2 port 0 is 1P, port 1 is 2P. Each port keeps
// its own snapshot, held buttons and pending presses; a port's pending presses are consumed only by that port's normal
// 0x42 poll. 1P: p1_device auto (the first controller, else the keyboard) / gamepad / keyboard. 2P: p2_device gamepad
// (the second controller; the first one when 1P plays on the keyboard) / keyboard (p2_key_*) / off. Port 1 shows a pad
// only while 2P has one (a controller, the keyboard, or DOD_PAD_SCRIPT2 in tests), so a single player sees the same
// SIO2 as before. The in-game menu (ps2_host_menu.h) owns Escape and 1P's controller START while it is usable.
namespace
{
    constexpr uint8_t kPadAnalogMarker = 0x73;
    constexpr uint8_t kPadStickCenter = 0x80;

    constexpr uint16_t PAD_LEFT = 0x0080u;
    constexpr uint16_t PAD_DOWN = 0x0040u;
    constexpr uint16_t PAD_RIGHT = 0x0020u;
    constexpr uint16_t PAD_UP = 0x0010u;
    constexpr uint16_t PAD_START = 0x0008u;
    constexpr uint16_t PAD_R3 = 0x0004u;
    constexpr uint16_t PAD_L3 = 0x0002u;
    constexpr uint16_t PAD_SELECT = 0x0001u;
    constexpr uint16_t PAD_SQUARE = 0x8000u;
    constexpr uint16_t PAD_CROSS = 0x4000u;
    constexpr uint16_t PAD_CIRCLE = 0x2000u;
    constexpr uint16_t PAD_TRIANGLE = 0x1000u;
    constexpr uint16_t PAD_R1 = 0x0800u;
    constexpr uint16_t PAD_L1 = 0x0400u;
    constexpr uint16_t PAD_R2 = 0x0200u;
    constexpr uint16_t PAD_L2 = 0x0100u;

    dod_input::KeyboardBindings g_keyboardBindings = dod_input::defaults();
    dod_input::StickBindings g_keyboardSticks{};
    int g_p1Device = dod_input::DeviceAuto;
    int g_p2Device = dod_input::DeviceGamepad;
    dod_input::KeyboardBindings g_keyboardBindings2 = dod_input::player2Defaults();
    dod_input::StickBindings g_keyboardSticks2{};

    struct HostPadSnapshot
    {
        uint8_t data[32] = {0x01, kPadAnalogMarker, 0xFF, 0xFF,
                            kPadStickCenter, kPadStickCenter, kPadStickCenter, kPadStickCenter};
        double sampledAt = 0.0;
        int source = -1; // -1 no device, 0 keyboard, 1/2 SDL slots A/B, 3 raylib fallback
        int32_t instance = -1;
    };

    struct HostPadState
    {
        HostPadSnapshot snapshot;
        uint16_t pending = 0u; // presses not yet sampled by this port's normal SIO2 poll
        uint16_t held = 0u;    // physical held state of the latest publication
        bool present = false;
    };

    std::mutex g_hostPadMutex;
    HostPadState g_hostPads[2];
    // Port 0 only: independent acknowledgement for the native mapper (dodRefreshNativePad): the IOP handshake cannot
    // consume the EE native mapper's short press before the mapper has observed it.
    uint16_t g_pendingLatePresses = 0u;
    bool g_lateReaderActive = false;
    bool g_hostHadFocus = false;
    std::atomic<int> g_p1Source{-1}, g_p2Source{-1};

    void neutralize(uint8_t *data)
    {
        data[2] = data[3] = 0xFF;
        data[4] = data[5] = data[6] = data[7] = kPadStickCenter;
    }

    void releaseCapturedInput() // caller holds g_hostPadMutex
    {
        for (HostPadState &pad : g_hostPads)
        {
            neutralize(pad.snapshot.data);
            pad.pending = pad.held = 0u;
        }
        g_pendingLatePresses = 0u;
    }

    uint16_t packetButtons(const uint8_t *data)
    {
        return static_cast<uint16_t>(data[2] | (static_cast<uint16_t>(data[3]) << 8));
    }

    void setPacketButtons(uint8_t *data, uint16_t buttons)
    {
        data[2] = static_cast<uint8_t>(buttons);
        data[3] = static_cast<uint8_t>(buttons >> 8);
    }

    uint16_t mappedButton(int key, const dod_input::KeyboardBindings &keys)
    {
        for (const dod_input::KeyboardBinding &binding : keys)
            if (key == binding.keys[0] || key == binding.keys[1])
                return binding.button;
        return 0u;
    }

    uint16_t keyboardButtons(const dod_input::KeyboardBindings &keys)
    {
        uint16_t buttons = 0xFFFFu;
        const bool escapeOwned = ps2_host_menu::escapeOwned();
        for (const dod_input::KeyboardBinding &binding : keys)
            for (int key : binding.keys)
                if (key != 0 && !(key == KEY_ESCAPE && escapeOwned) && IsKeyDown(key))
                    buttons = static_cast<uint16_t>(buttons & ~binding.button);
        return buttons;
    }

    // [DoD] Keyboard stick keys (1P and 2P): full deflection while held; opposite keys together cancel to centre.
    void applyKeyboardSticks(uint8_t *data, const dod_input::StickBindings &sticks)
    {
        const bool escapeOwned = ps2_host_menu::escapeOwned();
        const auto held = [escapeOwned](const std::array<int, 2> &keys)
        {
            return (keys[0] != 0 && !(keys[0] == KEY_ESCAPE && escapeOwned) && IsKeyDown(keys[0])) ||
                   (keys[1] != 0 && !(keys[1] == KEY_ESCAPE && escapeOwned) && IsKeyDown(keys[1]));
        };
        const auto axis = [&](size_t negative, size_t positive)
        {
            const int value = (held(sticks[positive]) ? 1 : 0) - (held(sticks[negative]) ? 1 : 0);
            return static_cast<uint8_t>(value < 0 ? 0x00 : value > 0 ? 0xFF : kPadStickCenter);
        };
        data[6] = axis(2, 3); // left stick X: left / right
        data[7] = axis(0, 1); // left stick Y: up / down
        data[4] = axis(6, 7); // right stick X
        data[5] = axis(4, 5); // right stick Y
    }

    // PS2 buttons held (active high) as the in-game menu's navigation bits.
    uint32_t menuPadBits(uint16_t held)
    {
        uint32_t bits = 0u;
        if (held & PAD_UP) bits |= PCSX2GS_PAD_UP;
        if (held & PAD_DOWN) bits |= PCSX2GS_PAD_DOWN;
        if (held & PAD_LEFT) bits |= PCSX2GS_PAD_LEFT;
        if (held & PAD_RIGHT) bits |= PCSX2GS_PAD_RIGHT;
        if (held & PAD_CROSS) bits |= PCSX2GS_PAD_ACCEPT;
        if (held & PAD_CIRCLE) bits |= PCSX2GS_PAD_BACK;
        if (held & PAD_L1) bits |= PCSX2GS_PAD_L1;
        if (held & PAD_R1) bits |= PCSX2GS_PAD_R1;
        return bits;
    }

    // Caller holds g_hostPadMutex.
    void publishPad(int port, HostPadSnapshot &snapshot, uint16_t buttons, uint16_t queued, bool present)
    {
        HostPadState &pad = g_hostPads[port];
        if (pad.present != present || pad.snapshot.source != snapshot.source || pad.snapshot.instance != snapshot.instance)
        {
            // Preserve device priority: input retained from the previous source must not leak through when this port's
            // device changes (only this port: a disconnect / swap must not drop the other player's presses).
            pad.pending = pad.held = 0u;
            if (port == 0)
                g_pendingLatePresses = 0u;
        }
        // Track physical held state only; a queued/frame-latched pulse must never generate another rising edge when the
        // next host frame releases it.
        const uint16_t held = static_cast<uint16_t>(~buttons);
        const uint16_t pressed = static_cast<uint16_t>(queued | (held & ~pad.held));
        pad.pending = static_cast<uint16_t>(pad.pending | pressed);
        if (port == 0 && g_lateReaderActive)
            g_pendingLatePresses = static_cast<uint16_t>(g_pendingLatePresses | pressed);
        pad.held = held;
        pad.present = present;
        // A queued down/up remains visible for this complete host publication, including multiple IOP polls before the
        // host publishes another frame.
        setPacketButtons(snapshot.data, static_cast<uint16_t>(buttons & ~queued));
        pad.snapshot = snapshot;
    }

    // [DoD] Reproducible test input: "seconds:BUTTON[:ms];..." (DOD_PAD_SCRIPT for 1P, DOD_PAD_SCRIPT2 for 2P).
    struct ScriptedPress
    {
        double at = 0.0;
        double until = 0.0;
        uint16_t button = 0u;
        uint8_t axis = 0u;
        uint8_t value = kPadStickCenter;
        bool padStart = false; // PADSTART: 1P's controller START, through the in-game menu's START hold
        bool logged = false;
        char name[12] = {};
    };

    std::vector<ScriptedPress> parsePadScript(const char *text)
    {
        std::vector<ScriptedPress> script;
        static constexpr struct { const char *name; uint16_t bit; uint8_t axis; uint8_t value; } kButtons[] = {
            {"UP", PAD_UP}, {"DOWN", PAD_DOWN}, {"LEFT", PAD_LEFT}, {"RIGHT", PAD_RIGHT}, {"START", PAD_START},
            {"SELECT", PAD_SELECT}, {"CROSS", PAD_CROSS}, {"CIRCLE", PAD_CIRCLE}, {"SQUARE", PAD_SQUARE},
            {"TRIANGLE", PAD_TRIANGLE}, {"L1", PAD_L1}, {"R1", PAD_R1}, {"L2", PAD_L2}, {"R2", PAD_R2},
            {"L3", PAD_L3}, {"R3", PAD_R3},
            {"LXNEG", 0, 6, 0}, {"LXPOS", 0, 6, 255},
            {"LYNEG", 0, 7, 0}, {"LYPOS", 0, 7, 255},
            {"RXNEG", 0, 4, 0}, {"RXPOS", 0, 4, 255},
            {"RYNEG", 0, 5, 0}, {"RYPOS", 0, 5, 255},
            {"PADSTART", 0, 0, kPadStickCenter}};
        for (const char *p = text; p && *p;)
        {
            double at = 0.0;
            char name[12] = {};
            unsigned ms = 120u;
            int used = 0;
            if (std::sscanf(p, "%lf:%11[A-Z0-9]%n", &at, name, &used) < 2)
                break;
            p += used;
            if (*p == ':')
            {
                int more = 0;
                std::sscanf(p, ":%u%n", &ms, &more);
                p += more;
            }
            for (const auto &button : kButtons)
            {
                if (std::strcmp(button.name, name) == 0)
                {
                    ScriptedPress press;
                    press.at = at;
                    press.until = at + ms / 1000.0;
                    press.button = button.bit;
                    press.axis = button.axis;
                    press.value = button.value;
                    press.padStart = std::strcmp(name, "PADSTART") == 0;
                    std::snprintf(press.name, sizeof(press.name), "%s", name);
                    script.push_back(press);
                }
            }
            while (*p && *p != ';')
                ++p;
            if (*p == ';')
                ++p;
        }
        return script;
    }

    // [shared host service] A menu over the game (the F2 cheat panel, the in-game menu) takes the input: the game then
    // gets a released pad.
    bool inputCaptured() { return dodCheatsMenuOpen() || ps2_host_menu::isOpen(); }
}

void dodConfigureKeyboardInput(const dod_input::KeyboardBindings &bindings)
{
    g_keyboardBindings = bindings;
}

void dodConfigureKeyboardSticks(const dod_input::StickBindings &sticks)
{
    g_keyboardSticks = sticks;
}

void dodConfigureKeyboardSticks2(const dod_input::StickBindings &sticks)
{
    g_keyboardSticks2 = sticks;
}

void dodConfigurePlayers(int p1, int p2, const dod_input::KeyboardBindings &keys2)
{
    g_p1Device = p1;
    g_p2Device = p2;
    g_keyboardBindings2 = keys2;
}

void dodPlayerSources(int *p1, int *p2)
{
    if (p1)
        *p1 = g_p1Source.load(std::memory_order_relaxed);
    if (p2)
        *p2 = g_p2Source.load(std::memory_order_relaxed);
}

// [DoD] Called on the window thread immediately after EndDrawing polls events.
// Capture queued presses as well as held keys: a down/up pair in one event
// poll leaves IsKeyDown false, but its press remains in GetKeyPressed's queue.
// Publish held state and retain presses until a normal SIO2 input poll samples
// them. The IOP thread must not read raylib globals.
void dodPollHostPadInput()
{
    HostPadSnapshot snapshot, snapshot2;
    uint8_t *data = snapshot.data;

    uint16_t btns = 0xFFFFu, btns2 = 0xFFFFu;
    constexpr int kGamepad = 0;
    const bool focused = IsWindowFocused();
    uint8_t padData[2][32];
    for (auto &slot : padData)
        std::memcpy(slot, data, sizeof(slot));
    DodGamepadSlot slots[2];
    dodPollGamepads(padData, slots, focused);
    const bool haveA = slots[0].instance >= 0, haveB = slots[1].instance >= 0;
    const bool p1Keyboard = g_p1Device == dod_input::DeviceKeyboard;
    const bool sdlGamepad = !p1Keyboard && haveA;
    const bool raylibPad = !p1Keyboard && !sdlGamepad && !dodGamepadBackendReady() && IsGamepadAvailable(kGamepad);
    // 1P set to "gamepad" ignores the keyboard even while no controller is connected.
    const bool useGamepad = sdlGamepad || raylibPad || g_p1Device == dod_input::DeviceGamepad;
    snapshot.source = sdlGamepad ? 1 : raylibPad ? 3 : useGamepad ? -1 : 0;
    auto clearBit = [&btns](uint16_t mask)
    { btns &= ~mask; };

    if (sdlGamepad)
    {
        std::memcpy(data, padData[0], sizeof(padData[0]));
        snapshot.instance = slots[0].instance;
        btns = packetButtons(data);
    }
    else if (raylibPad && focused)
    {
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_LEFT_FACE_UP))
            clearBit(PAD_UP);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_LEFT_FACE_DOWN))
            clearBit(PAD_DOWN);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_LEFT_FACE_LEFT))
            clearBit(PAD_LEFT);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT))
            clearBit(PAD_RIGHT);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_RIGHT_FACE_DOWN))
            clearBit(PAD_CROSS);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT))
            clearBit(PAD_CIRCLE);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_RIGHT_FACE_LEFT))
            clearBit(PAD_SQUARE);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_RIGHT_FACE_UP))
            clearBit(PAD_TRIANGLE);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_LEFT_TRIGGER_1))
            clearBit(PAD_L1);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_RIGHT_TRIGGER_1))
            clearBit(PAD_R1);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_LEFT_TRIGGER_2))
            clearBit(PAD_L2);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_RIGHT_TRIGGER_2))
            clearBit(PAD_R2);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_MIDDLE_RIGHT))
            clearBit(PAD_START);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_MIDDLE_LEFT))
            clearBit(PAD_SELECT);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_LEFT_THUMB))
            clearBit(PAD_L3);
        if (IsGamepadButtonDown(kGamepad, GAMEPAD_BUTTON_RIGHT_THUMB))
            clearBit(PAD_R3);

        float lx = GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_LEFT_X);
        float ly = GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_LEFT_Y);
        float rx = GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_RIGHT_X);
        float ry = GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_RIGHT_Y);
        data[6] = static_cast<uint8_t>(128 + lx * 127);
        data[7] = static_cast<uint8_t>(128 + ly * 127);
        data[4] = static_cast<uint8_t>(128 + rx * 127);
        data[5] = static_cast<uint8_t>(128 + ry * 127);
    }
    else if (!useGamepad && focused)
    {
        btns = keyboardButtons(g_keyboardBindings);
        applyKeyboardSticks(data, g_keyboardSticks);
    }

    // [DoD 2026-11-24] 1P's controller: its held buttons navigate the in-game menu, and its START belongs to the menu
    // (held 1 s opens it; a shorter press reaches the game as START when let go, below). 2P never opens the menu.
    const bool p1OnPad = sdlGamepad || raylibPad;
    const uint16_t p1PadHeld = p1OnPad ? static_cast<uint16_t>(~btns) : 0u;
    bool p1PadStart = (p1PadHeld & PAD_START) != 0u;
    const bool startOwned = ps2_host_menu::startOwned();
    if (startOwned && p1OnPad)
        btns = static_cast<uint16_t>(btns | PAD_START);

    // [DoD 2026-11-24] 2P: the second controller (or the first when 1P plays on the keyboard), the 2P keyboard keys, or
    // nothing. Neither controller player borrows the other's slot; 2P keeps a working slot B when slot A empties.
    static const bool script2Configured = []
    {
        const char *text = std::getenv("DOD_PAD_SCRIPT2");
        return text && *text;
    }();
    const bool keyboard2 = g_p2Device == dod_input::DeviceKeyboard;
    int p2Slot = -1;
    if (g_p2Device == dod_input::DeviceGamepad)
    {
        if (!p1Keyboard)
            p2Slot = haveB ? 1 : -1;
        else if (haveB && g_p2Source.load(std::memory_order_relaxed) == 2)
            p2Slot = 1;
        else
            p2Slot = haveA ? 0 : haveB ? 1 : -1;
        if (p2Slot >= 0)
        {
            std::memcpy(snapshot2.data, padData[p2Slot], sizeof(snapshot2.data));
            btns2 = packetButtons(snapshot2.data);
            snapshot2.source = p2Slot + 1;
            snapshot2.instance = slots[p2Slot].instance;
        }
    }
    else if (keyboard2)
    {
        snapshot2.source = 0;
        if (focused)
        {
            btns2 = keyboardButtons(g_keyboardBindings2);
            applyKeyboardSticks(snapshot2.data, g_keyboardSticks2);
        }
    }

    // [DoD] Reproducible test input: DOD_PAD_SCRIPT="seconds:BUTTON[:ms];..." holds BUTTON (UP, DOWN, LEFT, RIGHT,
    // START, SELECT, CROSS, CIRCLE, SQUARE, TRIANGLE, L1, R1, L2, R2, L3, R3) for ms (default 120) from that host
    // time on. LXNEG/LXPOS, LYNEG/LYPOS and RX/RY variants drive the
    // internal test pad axes without desktop input. Each command is logged once.
    // [DoD 2026-11-24] PADSTART is 1P's controller START (through the in-game menu's hold, as a real controller);
    // DOD_PAD_SCRIPT2 uses the same format and clock for 2P (SIO2 port 1, which then shows a pad).
    {
        static std::vector<ScriptedPress> s_script = parsePadScript(std::getenv("DOD_PAD_SCRIPT"));
        static std::vector<ScriptedPress> s_script2 = parsePadScript(std::getenv("DOD_PAD_SCRIPT2"));
        // [DoD] DOD_TEST_AUTOSTART=1 (automated tests): from 40 s START and CIRCLE are pressed in turn every 1.5 s until
        // the game starts a new game (the runner sets g_dodTestNewGameAt from its 0x360810 hook), and the script's
        // times count from that moment - boot time varies from run to run.
        static const bool autostart = std::getenv("DOD_TEST_AUTOSTART") != nullptr;
        // DOD_TEST_EXIT_AFTER=<s>: the game exits that long after the new game started, so each automated run tests
        // the same length of play however long the boot took.
        static const double exitAfter = []() { const char *v = std::getenv("DOD_TEST_EXIT_AFTER"); return v ? std::atof(v) : 0.0; }();
        double now = GetTime();
        if (exitAfter > 0.0)
        {
            const double newGameAt = g_dodTestNewGameAt.load(std::memory_order_acquire);
            static bool closing = false;
            if (!closing && newGameAt >= 0.0 && now >= newGameAt + exitAfter)
            {
                // Close the window as the user would (WM_CLOSE): the normal shutdown stops the GS thread first.
                // (std::_Exit left PCSX2's GS thread running into the process teardown - a crash report each run.)
                closing = true;
                std::fprintf(stderr, "[dod-test] exit %.1f s after the new game\n", now - newGameAt);
                std::fflush(nullptr);
#if defined(_WIN32)
                PostMessageW(GetWindowHandle(), 0x0010u /* WM_CLOSE */, 0u, 0);
#else
                std::_Exit(0);
#endif
            }
        }
        if (autostart)
        {
            // DOD_TEST_AUTOSTART=<s> (more than 1): the presses start that many seconds after the boot (1 = 40 s).
            static const double autostartAt = []() { const char *v = std::getenv("DOD_TEST_AUTOSTART"); const double s = v ? std::atof(v) : 0.0; return s > 1.0 ? s : 40.0; }();
            const double newGameAt = g_dodTestNewGameAt.load(std::memory_order_acquire);
            if (newGameAt < 0.0)
            {
                if (now >= autostartAt)
                {
                    const double phase = std::fmod(now - autostartAt, 3.0);
                    if (phase < 0.15)
                        clearBit(PAD_START);
                    else if (phase >= 1.5 && phase < 1.65)
                        clearBit(PAD_CIRCLE);
                }
                now = -1.0; // no scripted press before the new game
            }
            else
            {
                now -= newGameAt;
                // [DoD] DOD_PAD_SCRIPT_FRAMES=<address> (RUNTIME_PATCHES row 124): the script's seconds are game frames
                // from the new game on (the u32 at that address, DoD's frame counter 0x817730; 60 a second), not host
                // time. The game logic advances once per game frame and stands still while a load holds the frame, so
                // the same script reaches the same game state here and in PCSX2 (tools/scripts/diag/pcsx2_compare.py
                // --clock frames), although loads take different times on the two.
                static const uint32_t frameAddr = []() {
                    const char *v = std::getenv("DOD_PAD_SCRIPT_FRAMES");
                    return v ? static_cast<uint32_t>(std::strtoul(v, nullptr, 0)) : 0u;
                }();
                uint8_t *rdram = g_dodTestRdram.load(std::memory_order_acquire);
                if (frameAddr != 0u && rdram != nullptr && frameAddr + 4u <= 0x2000000u) // within the 32 MB of RAM
                {
                    static int64_t baseFrame = -1;
                    uint32_t frame = 0u;
                    std::memcpy(&frame, rdram + frameAddr, 4);
                    if (baseFrame < 0)
                    {
                        baseFrame = frame;
                        std::fprintf(stderr, "[dod-test] key script on game frames from 0x%X (frame %u)\n", frameAddr, frame);
                    }
                    now = static_cast<double>(static_cast<uint32_t>(frame - static_cast<uint32_t>(baseFrame))) / 60.0;
                }
            }
        }
        for (ScriptedPress &press : s_script)
        {
            if (now >= press.at && now < press.until)
            {
                if (press.padStart)
                {
                    if (startOwned)
                        p1PadStart = true;
                    else
                        clearBit(PAD_START);
                }
                else if (press.axis)
                    data[press.axis] = press.value;
                else
                    clearBit(press.button);
                if (!press.logged)
                {
                    press.logged = true;
                    std::fprintf(stderr, "[pad] script t=%.3f %s\n", now, press.name);
                }
            }
        }
        for (ScriptedPress &press : s_script2)
        {
            if (now >= press.at && now < press.until)
            {
                if (press.axis)
                    snapshot2.data[press.axis] = press.value;
                else if (!press.padStart)
                    btns2 = static_cast<uint16_t>(btns2 & ~press.button);
                if (!press.logged)
                {
                    press.logged = true;
                    std::fprintf(stderr, "[pad] script2 t=%.3f %s\n", now, press.name);
                }
            }
        }
    }
    ps2_host_menu::setHostPad(startOwned ? menuPadBits(p1PadHeld) : 0u, startOwned && p1PadStart);

    // Always drain the queue, including while a gamepad owns the input, so
    // discarded keyboard presses cannot become stale input on disconnection.
    snapshot.sampledAt = snapshot2.sampledAt = GetTime();
    static const bool traceKeys = std::getenv("DOD_PAD_TRACE") != nullptr;
    static unsigned keyTraceCount = 0;
    uint16_t queuedPresses = 0u, queued2 = 0u;
    for (int key = GetKeyPressed(); key != 0; key = GetKeyPressed())
    {
        if (key == KEY_ESCAPE && ps2_host_menu::escapeOwned())
            continue; // the in-game menu decides (hold = menu, short press = takeEscapeTap below)
        const uint16_t mapped = mappedButton(key, g_keyboardBindings);
        if (focused && !useGamepad)
            queuedPresses = static_cast<uint16_t>(queuedPresses | mapped);
        if (focused && keyboard2)
            queued2 = static_cast<uint16_t>(queued2 | mappedButton(key, g_keyboardBindings2));
        if (traceKeys && keyTraceCount < 128u)
        {
            std::fprintf(stderr, "[pad] key t=%.3f code=%d mapped=%04X gamepad=%d\n",
                         snapshot.sampledAt, key, static_cast<unsigned>(mapped), useGamepad ? 1 : 0);
            ++keyTraceCount;
        }
    }

    // [DoD 2026-11-24] A short Escape press (released before the in-game menu's hold time) reaches the game once as
    // Escape's mapped button; a short press of 1P's controller START as START.
    if (ps2_host_menu::takeEscapeTap() && focused)
    {
        if (!useGamepad)
            queuedPresses = static_cast<uint16_t>(queuedPresses | mappedButton(KEY_ESCAPE, g_keyboardBindings));
        if (keyboard2)
            queued2 = static_cast<uint16_t>(queued2 | mappedButton(KEY_ESCAPE, g_keyboardBindings2));
    }
    if (ps2_host_menu::takeStartTap())
    {
        queuedPresses = static_cast<uint16_t>(queuedPresses | PAD_START);
        std::fprintf(stderr, "[pad] 1P START (short press, released)\n");
    }

    // [DoD] The F2 cheat menu (dod_cheats.cpp) navigates with this frame's buttons; while it or the in-game menu is open
    // the game gets a released pad (sticks centred, no queued presses) on both ports.
    dodCheatsSetHostPad(static_cast<uint16_t>(btns & ~queuedPresses), useGamepad);
    const bool captured = inputCaptured();
    // Each controller vibrates with its own player's motors.
    dodUpdateGamepadRumble(sdlGamepad ? 0 : p2Slot == 0 ? 1 : -1, p2Slot == 1 ? 1 : -1, focused && !captured);
    if (captured)
    {
        btns = btns2 = 0xFFFFu;
        queuedPresses = queued2 = 0u;
        neutralize(snapshot.data);
        neutralize(snapshot2.data);
    }

    std::lock_guard<std::mutex> lock(g_hostPadMutex);
    if (captured || (g_hostHadFocus && !focused))
        releaseCapturedInput();
    g_hostHadFocus = focused;
    g_p1Source.store(snapshot.source, std::memory_order_relaxed);
    g_p2Source.store(snapshot2.source, std::memory_order_relaxed);
    publishPad(0, snapshot, btns, queuedPresses, true);
    publishPad(1, snapshot2, btns2, queued2, p2Slot >= 0 || keyboard2 || script2Configured);
}

static bool readHostPadSnapshot(int port, uint8_t *data, size_t size, bool consumePresses, bool requirePresent = true)
{
    if (port < 0 || port > 1 || !data || size < 32)
        return false;

    std::lock_guard<std::mutex> lock(g_hostPadMutex);
    if (inputCaptured())
        releaseCapturedInput();
    HostPadState &pad = g_hostPads[port];
    if (requirePresent && port == 1 && !pad.present)
        return false;
    const HostPadSnapshot &snapshot = pad.snapshot;
    std::memcpy(data, snapshot.data, sizeof(snapshot.data));
    const uint16_t pending = pad.pending;
    const uint16_t btns = static_cast<uint16_t>(packetButtons(data) & ~pending);
    setPacketButtons(data, btns);
    if (consumePresses)
    {
        // A retained press may first be sampled several host frames later.
        // Preserve that delivered state through the current publication too,
        // so an IOP catch-up poll cannot overwrite it before the EE can read.
        setPacketButtons(pad.snapshot.data, btns);
        pad.pending = 0u;
    }

    // [DoD] Bounded, opt-in evidence for the host -> SIO2 button path.
    static const bool tracePad = std::getenv("DOD_PAD_TRACE") != nullptr;
    static int lastButtons[2] = {-1, -1}, lastSource[2] = {-2, -2};
    static unsigned traceCount[2] = {};
    if (tracePad && traceCount[port] < 1024u && (lastButtons[port] != btns || lastSource[port] != snapshot.source))
    {
        std::fprintf(stderr, "[pad] host t=%.3f port=%d source=%d instance=%d buttons=%04X sticks=%u,%u,%u,%u pending=%04X consume=%d\n",
                     snapshot.sampledAt, port, snapshot.source, snapshot.instance, static_cast<unsigned>(btns),
                     data[4], data[5], data[6], data[7], static_cast<unsigned>(pending), consumePresses ? 1 : 0);
        lastButtons[port] = btns;
        lastSource[port] = snapshot.source;
        ++traceCount[port];
    }
    return true;
}

bool PSPadBackend::readState(int port, int /*slot*/, uint8_t *data, size_t size)
{
    // Existing HLE pad readers perform a complete input sample too; an open slot without a device reads neutral.
    return readHostPadSnapshot(port, data, size, true, false);
}

// Configuration / device-presence queries must not acknowledge input events.
bool dodPeekHostPadInput(uint8_t *data, size_t size)
{
    return readHostPadSnapshot(0, data, size, false);
}

bool dodPeekHostPad2Input(uint8_t *data, size_t size)
{
    return readHostPadSnapshot(1, data, size, false);
}

// Runner-only bridge for a normal, button-bearing SIO2 0x42 transaction.
// Sampling and consumption share the lock, so a later host press cannot be
// erased by a delayed acknowledgement of an older packet.
bool dodReadHostPadInputForPoll(uint8_t *data, size_t size)
{
    return readHostPadSnapshot(0, data, size, true);
}

bool dodReadHostPad2InputForPoll(uint8_t *data, size_t size)
{
    return readHostPadSnapshot(1, data, size, true);
}

// DoD native mapper 0x131370, after successful DBCMAN/DS2O_D read 0x1367A8.
// Only the primary handle and the observed DS2 analog/pressure packet lengths
// are eligible. Original presence, handshake, mapping, edges and rumble remain.
// [DoD 2026-11-24] The primary handle is 1P (port 0); 2P's handle keeps the original DBCMAN data.
void dodRefreshNativePad(uint8_t* ram, uint32_t base, uint32_t device, uint32_t length)
{
    if (!ram || (length != 6u && length != 18u) || base > 0x2000000u - 64u ||
        device > 0x2000000u - 32u) return;
    uint32_t handle = 0, signature = 0;
    std::memcpy(&handle, ram + device + 20u, 4);
    std::memcpy(&signature, ram + 0x131370u, 4);
    if (handle != 0 || signature != 0x92060029u) return;
    uint8_t fresh[32];
    uint16_t pending = 0;
    double sampledAt = 0;
    {
        std::lock_guard<std::mutex> lock(g_hostPadMutex);
        if (inputCaptured())
            releaseCapturedInput();
        const HostPadState &pad = g_hostPads[0];
        std::memcpy(fresh, pad.snapshot.data, sizeof(fresh));
        pending = g_pendingLatePresses;
        const uint16_t buttons = static_cast<uint16_t>(~pad.held & ~pending);
        fresh[2] = uint8_t(buttons); fresh[3] = uint8_t(buttons >> 8);
        // Match SIO2's existing digital -> DS2 pressure policy. Header and
        // packet length remain those validated by the original native stack.
        constexpr uint16_t pressureBits[] = {0x20,0x80,0x10,0x40,0x1000,0x2000,
                                             0x4000,0x8000,0x400,0x800,0x100,0x200};
        for (unsigned i=0; i<12; ++i) fresh[8+i] = (buttons & pressureBits[i]) ? 0 : 255;
        sampledAt = pad.snapshot.sampledAt;
        g_lateReaderActive = true;
        g_pendingLatePresses = 0u;
    }
    const uint16_t oldButtons = uint16_t(ram[base+40]) | (uint16_t(ram[base+41])<<8);
    std::memcpy(ram + base + 40u, fresh + 2, length);
    // Bounded opt-in trace of native delivery, not a claim about animation or
    // physical device-to-monitor latency. No timer/readback in normal runs.
    static const bool trace = std::getenv("DOD_LATENCY_TRACE") != nullptr;
    if (trace)
    {
        static uint16_t last = 0xffff;
        static unsigned n = 0;
        const uint16_t buttons = uint16_t(fresh[2]) | (uint16_t(fresh[3])<<8);
        if ((buttons != last || pending) && n < 2048)
        {
            uint32_t field=0; std::memcpy(&field,ram+0x817734u,4);
            std::fprintf(stderr,"[pad-late] n=%u field=%u old=%04x new=%04x pending=%04x length=%u sample=%.6f\n",
                         ++n,field,oldButtons,buttons,pending,length,sampledAt);
            last=buttons;
        }
    }
}
