#ifndef PS2_HOST_MENU_H
#define PS2_HOST_MENU_H

// [DoD 2026-11-24, ported from the Ultraman port's ps2_host_menu] In-game menu: hold Escape for 0.75 s, or the START
// button of 1P's controller for 1 s, to open it over the game (drawn with the GS's ImGui menu, pcsx2gs_api.h set_menu
// table version 5): a rail that slides in from the left with a page panel beside it. Pages: display (window /
// borderless / exclusive fullscreen, window size, internal resolution), controllers (attached pads, 1P / 2P devices,
// swapping the two controllers), diagnostics (the perf line, this PC, the diagnostics package; ps2_host_report.h) and exit
// with a confirmation. Only 1P's controller opens it (2P's START always goes to the game).
// A short Escape press still reaches the game once as its mapped button (circle by default), and a short press of 1P's
// START as START, when the key / button is let go. While the menu is open the game gets a released pad (it keeps
// running: the menu does not pause it). Neutral until the runner calls enable() and while the PCSX2 GS is not the
// renderer (the CPU raster cannot draw the menu). The F2 cheat panel (dod_cheats.cpp) and this menu never show together.
//
// Test hook (never packaged, hidden runs): PS2_HOST_MENU_TEST="seconds:action[:value];..." with actions esc_down,
// esc_up, start_down, start_up (1P's controller START), page (main / display / controllers / report / exit), scale (1..8),
// window (WxH), mode (window / borderless / exclusive), p1 (auto / gamepad / keyboard), p2 (gamepad / keyboard / off),
// swap, overlay (0 / 1), export, back, close and exit. DOD_PAD_SCRIPT's PADSTART presses 1P's controller START through
// the same path as a real controller (ps2_pad.cpp).

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ps2_host_menu
{
    struct Hooks
    {
        // Persists a setting the menu changed (dod.ini keys window, fullscreen, fullscreen_mode, p1_device, p2_device);
        // empty = this session only.
        std::function<void(const std::string &key, const std::string &value)> save;
        // 1P / 2P devices (dod_input::PlayerDevice values).
        std::function<void(int p1, int p2)> setPlayers;
        int p1 = 0;
        int p2 = 1;
        // The display mode the game started in: 0 window, 1 borderless fullscreen, 2 exclusive fullscreen (dod.ini
        // fullscreen / fullscreen_mode). Window <-> borderless switch at once; exclusive fullscreen only at the next start.
        int displayMode = 0;
        // One line on the controllers page about the 2P keyboard keys ("" = none).
        std::string keys2Text;
        // Leaves the game; empty = close the window the normal way (WM_CLOSE, the shutdown a user close takes).
        std::function<void()> exit;
        // The sidebar's look (GS menu table version 5): the rail cap's title and sub-title, and the colors in
        // PCSX2GS_THEME_* order (R in the low byte); empty = the GS's neutral set.
        std::string title = "游戏菜单";
        std::string subtitle = "MENU";
        std::vector<uint32_t> theme;
    };

    // Window thread, before the host loop: turns the menu on.
    void enable(const Hooks &hooks);
    bool enabled();
    // Any thread: the menu is open, or was just closed and the keys / buttons used in it are still held (the game gets a
    // released pad).
    bool isOpen();
    // Window thread, once per host frame, before the pad poll: Escape / START holds, requests, the menu's input.
    void hostTick();
    // ps2_pad.cpp (window thread): the menu owns the Escape key (its hold opens the menu); a short press is handed back
    // once through takeEscapeTap() for the game's own mapping.
    bool escapeOwned();
    bool takeEscapeTap();
    // ps2_pad.cpp (window thread): the menu owns 1P's controller START (its hold opens the menu); a short press is
    // handed back once through takeStartTap().
    bool startOwned();
    bool takeStartTap();
    // ps2_pad.cpp (window thread), every poll: 1P's controller this frame, as PCSX2GS_PAD_* bits held (the menu's
    // navigation; 0 when 1P plays on the keyboard), and whether its START is held.
    void setHostPad(uint32_t padBits, bool start);
}

#endif // PS2_HOST_MENU_H
