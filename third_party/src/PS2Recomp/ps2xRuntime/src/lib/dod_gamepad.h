#pragma once
#include <cstdint>

// SDL is owned exclusively by the host/window thread. The IOP only publishes
// motor requests; it never waits for USB/Bluetooth I/O.
// [DoD 2026-11-24] Two controllers (1P / 2P, from the Ultraman port's dual input): SDL slots 0 and 1 hold the first two
// controllers by joystick instance (hot-plug keeps a live controller in its slot); ps2_pad.cpp decides which player
// uses which slot.
void dodConfigureGamepad(bool rumbleEnabled);
// IOP thread: the guest's motors of SIO2 port 0 (1P) or 1 (2P).
void dodRequestPadRumble(int port, uint8_t large, uint8_t small);
// Brief combat feedback for 1P, mixed with the guest's motor request on the host thread.
void dodRequestCombatRumble(uint8_t large, uint32_t durationMs);
struct DodGamepadSlot
{
    int32_t instance = -1; // SDL connection identity; -1 = no controller
    int family = 0;        // 0 none, 1 PlayStation, 2 Xbox layout, 3 Nintendo
};
// Window thread: updates both slots. Packets are initialized to neutral by the caller and stay neutral while the
// window is not focused (the slots still report their controllers).
void dodPollGamepads(uint8_t (&data)[2][32], DodGamepadSlot (&slots)[2], bool focused);
bool dodGamepadBackendReady();
// Window thread, after each poll: the guest port (0 / 1) whose motors drive each slot's controller (-1 = none), then the
// motor output. focused = false stops them.
void dodUpdateGamepadRumble(int slot0Port, int slot1Port, bool focused);
void dodShutdownGamepad();
// Attached game controllers for the in-game menu. slot 0 = first, 1 = second, -1 = not used. Window thread.
struct DodGamepadInfo
{
    char name[96];
    int family;
    int slot;
};
int dodGamepadDescribe(DodGamepadInfo *out, int max);
// Swaps the first and the second controller; false unless both are connected. Window thread.
bool dodGamepadSwap();
