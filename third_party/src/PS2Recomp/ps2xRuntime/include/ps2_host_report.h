#ifndef PS2_HOST_REPORT_H
#define PS2_HOST_REPORT_H

// [DoD 2026-11-22, ported from PS2Recomp-Fixer's ps2_host_report] Player-facing performance line and diagnostics
// package, shown in the F2 panel (dod_cheats.cpp).
//
// Perf line: once a second the window thread samples the fields presented, the game's own frames (DISPFB changes) and
// the CPU time of the EE (GameThread) and GS threads, and (when on) shows one line at the bottom left of the image
// through the GS's on-screen text: "30 fps (60 fields/s) | EE 48% | GS 10% | D3D11 3x". A player's screenshot then
// tells whether a slowdown is the CPU (EE near 100 % of a core), the GPU/driver (GS high, EE low) or the game itself
// (frames halved, fields steady). Saved as perf_overlay = 0/1 in dod.ini (the launcher keeps unknown keys).
// Diagnostics package: <exe>\logs\diagnostics-<time>.zip (stored) with summary.txt (exe, CPU, OS, memory, GPU,
// renderer, the last minute of samples, crash dumps), logs\last-run.log and last-run.prev.log (main.cpp writes them
// when the game runs without a visible console, i.e. from the launcher), logs\gpu.txt, dod.ini and the two newest crash
// dumps. Saves and game data are never included. Written on a worker thread.
// Tests: DOD_PERF_OVERLAY=1 (or PS2_PERF_OVERLAY=1) turns the line on at start; DOD_TEST_DIAG_AT=<seconds> then flips
// the line through the same call the menu uses (so dod.ini is written) and exports a package.

#include <string>

namespace ps2_host_report
{
    // Window thread: the saved setting at start (does not write dod.ini).
    void setOverlay(bool on);
    // Window thread: the menu's checkbox; also saves perf_overlay in dod.ini.
    void setOverlayAndSave(bool on);
    bool overlay();
    // Window thread, once per host frame: samples, updates the line, runs the test actions.
    void hostTick();
    // Any thread: the last sample as one line ("" before the first second).
    std::string lastSample();
    // Any thread: CPU / GPU / renderer lines for the menu.
    std::string hostSummary();
    // Any thread: starts writing the package (ignored while one is being written).
    void exportDiagnostics();
    // Any thread: "" before any export, else a short user-facing status (busy / written to ... / failed).
    std::string exportStatus();
    // [DoD 2026-11-24] Window thread: sets "key = value" in dod.ini next to the EXE, keeping every other line (the
    // in-game menu's settings). False when the file could not be written.
    bool saveSetting(const char *key, const char *value);
}

#endif
