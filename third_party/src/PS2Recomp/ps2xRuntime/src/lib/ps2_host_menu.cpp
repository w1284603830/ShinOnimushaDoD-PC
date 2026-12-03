// [DoD 2026-11-24] In-game menu: see include/ps2_host_menu.h (ported from the Ultraman port's ps2_host_menu.cpp; the
// pages and the START hold are this port's). UTF-8 source (/utf-8): the texts are Simplified Chinese, as the game's.
#include "ps2_host_menu.h"

#include "dod_cheats.h"
#include "dod_gamepad.h"
#include "dod_input_settings.h"
#include "gs/dod_pcsx2_gs.h"
#include "gs/pcsx2gs_api.h"
#include "ps2_host_report.h"

#include <raylib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
// Only this from user32 (windows.h clashes with raylib's names), as ps2_pad.cpp.
extern "C" __declspec(dllimport) int __stdcall PostMessageW(void *window, unsigned int message, unsigned long long wparam,
                                                            long long lparam);
#endif

namespace ps2_host_menu
{
    namespace
    {
        enum Page : int { PageMain = 0, PageDisplay = 1, PageControllers = 2, PageExit = 3, PageReport = 4 };
        enum Mode : int { ModeWindow = 0, ModeBorderless = 1, ModeExclusive = 2 };

        // What the menu shows: written on the window thread, copied by the draw callback (GS thread).
        struct State
        {
            bool hidden = false;
            int liveMode = ModeWindow, savedMode = ModeWindow;
            int windowW = 0, windowH = 0;
            int scale = 1;
            std::vector<std::pair<int, int>> sizes;
            std::vector<DodGamepadInfo> pads;
            int p1 = dod_input::DeviceAuto, p2 = dod_input::DeviceGamepad;
            int p1Source = -1, p2Source = -1;
            std::string keys2Text;
        };

        // What the user chose: set by the draw callback, applied on the window thread.
        struct Request
        {
            int scale = 0;
            int mode = -1;
            int windowW = 0, windowH = 0;
            int p1 = -1, p2 = -1;
            bool swap = false;
            bool exit = false;
            bool close = false;
            int overlay = -1;
            bool exportReport = false;
        };

        // Slide timing (seconds on the steady clock; the draw callback runs on the GS thread).
        constexpr double kSlideSeconds = 0.22;
        std::atomic<double> g_openedAt{0.0};
        std::atomic<double> g_closingAt{-1.0};
        std::atomic<double> g_pageAt{0.0};

        double clockSeconds()
        {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        float easeOut(double elapsed)
        {
            const double t = std::clamp(elapsed / kSlideSeconds, 0.0, 1.0);
            return static_cast<float>(1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t));
        }

        std::atomic<bool> g_enabled{false};
        std::atomic<bool> g_open{false};
        std::atomic<bool> g_guard{false}; // closed, but the keys / buttons used in it are still held
        std::atomic<int> g_page{PageMain};
        std::atomic<uint32_t> g_pad{0u};
        std::atomic<bool> g_padStart{false};
        Hooks g_hooks;
        std::mutex g_lock;
        State g_state;
        Request g_request;
        int g_liveMode = ModeWindow, g_savedMode = ModeWindow; // window thread

        // Escape: held for kEscHoldSeconds opens the menu; a shorter press is handed back to the game.
        constexpr double kEscHoldSeconds = 0.75;
        double g_escDownAt = -1.0;
        bool g_escConsumed = false; // this hold opened or closed the menu (or closed the F2 panel): ignored until released
        bool g_escTap = false;
        bool g_prevEsc = false;
        // 1P's controller START: held for kStartHoldSeconds opens the menu; a shorter press goes to the game.
        constexpr double kStartHoldSeconds = 1.0;
        double g_startDownAt = -1.0;
        bool g_startConsumed = false;
        bool g_startTap = false;
        bool g_prevStart = false;
        uint32_t g_prevPad = 0u;
        bool g_testEscDown = false, g_testStartDown = false;

        const char *deviceName(int device)
        {
            switch (device)
            {
            case dod_input::DeviceGamepad: return "gamepad";
            case dod_input::DeviceKeyboard: return "keyboard";
            case dod_input::DeviceOff: return "off";
            default: return "auto";
            }
        }

        const char *modeName(int mode)
        {
            return mode == ModeExclusive ? "独占全屏" : mode == ModeBorderless ? "无边框全屏" : "窗口";
        }

        const char *familyName(int family)
        {
            return family == 1 ? "PS 布局" : family == 2 ? "Xbox 布局" : family == 3 ? "任天堂布局" : "手柄";
        }

        const char *sourceName(int source)
        {
            switch (source)
            {
            case 0: return "键盘";
            case 1: return "第一个手柄";
            case 2: return "第二个手柄";
            case 3: return "手柄";
            default: return "无（没有可用的手柄）";
            }
        }

        void save(const char *key, const std::string &value)
        {
            if (g_hooks.save)
                g_hooks.save(key, value);
        }

        void request(const std::function<void(Request &)> &change)
        {
            std::lock_guard<std::mutex> lock(g_lock);
            change(g_request);
        }

        void setPage(int page)
        {
            g_page.store(page);
            g_pageAt.store(clockSeconds());
        }

        // ---------------------------------------------------------------- drawing (GS thread)
        // The pages use the sidebar widgets of GS menu table version 5; an older table gets radio buttons and plain
        // headings in a centered panel (drawCentered).

        bool sidebarUi(const Pcsx2GsUi *ui) { return ui->version >= 5u && ui->begin_sidebar; }

        bool seg(const Pcsx2GsUi *ui, const char *label, bool selected)
        {
            if (sidebarUi(ui))
                return ui->segment(label, selected ? 1 : 0) != 0;
            return ui->radio(label, selected ? 1 : 0) != 0;
        }

        void pageTitle(const Pcsx2GsUi *ui, const char *text)
        {
            if (sidebarUi(ui))
                ui->page_title(text);
        }

        void section(const Pcsx2GsUi *ui, const char *text)
        {
            if (sidebarUi(ui))
                ui->section(text);
            else
                ui->separator_text(text);
        }

        void pageDisplay(const Pcsx2GsUi *ui, const State &s)
        {
            char now[160];
            pageTitle(ui, "画面设置");
            section(ui, "显示方式");
            ui->begin_disabled(s.hidden);
            for (int mode = ModeWindow; mode <= ModeExclusive; ++mode)
            {
                if (mode != ModeWindow)
                    ui->same_line();
                char label[48];
                std::snprintf(label, sizeof(label), "%s##mode%d", modeName(mode), mode);
                if (seg(ui, label, s.savedMode == mode) && s.savedMode != mode)
                    request([mode](Request &r) { r.mode = mode; });
            }
            ui->end_disabled();
            if (s.liveMode == ModeWindow)
                std::snprintf(now, sizeof(now), "现在：窗口 %d × %d", s.windowW, s.windowH);
            else
                std::snprintf(now, sizeof(now), "现在：%s", modeName(s.liveMode));
            ui->text_disabled(now);
            if (s.hidden)
                ui->text_disabled("后台测试窗口不能切换显示方式");
            else if (s.savedMode != s.liveMode)
            {
                std::snprintf(now, sizeof(now), "下次启动时改为%s（独占全屏只在启动时切换）", modeName(s.savedMode));
                ui->text_disabled(now);
            }

            section(ui, "窗口大小");
            ui->begin_disabled(s.liveMode != ModeWindow);
            for (size_t i = 0; i < s.sizes.size(); ++i)
            {
                const auto [w, h] = s.sizes[i];
                const bool current = w == s.windowW && h == s.windowH;
                char label[48];
                std::snprintf(label, sizeof(label), "%d × %d##size%zu", w, h, i);
                if (i % 3 != 0)
                    ui->same_line();
                if (seg(ui, label, current && s.liveMode == ModeWindow) && !current)
                    request([w = w, h = h](Request &r) { r.windowW = w; r.windowH = h; });
            }
            ui->end_disabled();
            if (s.liveMode != ModeWindow)
                ui->text_disabled("全屏时使用显示器的分辨率；切回窗口后可选");

            section(ui, "内部分辨率");
            static const char *const kScales[] = {"1×", "2×", "3×", "4×", "5×", "6×"};
            for (int i = 0; i < 6; ++i)
            {
                if (i != 0)
                    ui->same_line();
                if (seg(ui, kScales[i], s.scale == i + 1) && s.scale != i + 1)
                    request([i](Request &r) { r.scale = i + 1; });
            }
            std::snprintf(now, sizeof(now), "现在 %d×：%d × %d（原生 640 × 448）", s.scale, 640 * s.scale, 448 * s.scale);
            ui->text_disabled(now);
            ui->text_disabled("越高越清晰，也越吃显卡；立即生效，只在本次运行有效");
            ui->text_disabled("下次启动仍按启动器「内部渲染精度」自动选择");
        }

        void pageControllers(const Pcsx2GsUi *ui, const State &s)
        {
            char now[200];
            pageTitle(ui, "控制器");
            section(ui, "已连接的手柄");
            if (s.pads.empty())
                ui->text_disabled("没有检测到手柄（插入后会自动识别）");
            for (size_t i = 0; i < s.pads.size(); ++i)
            {
                const DodGamepadInfo &pad = s.pads[i];
                // Who plays on it: 1P only ever uses the first controller, 2P the second (or the first when 1P plays
                // on the keyboard).
                const int source = pad.slot + 1;
                const char *role = pad.slot < 0 ? "未使用" : s.p1Source == source ? "1P" : s.p2Source == source ? "2P" : "未使用";
                std::snprintf(now, sizeof(now), "%zu. %s · %s — %s", i + 1, pad.name, familyName(pad.family), role);
                if (pad.slot >= 0 && std::strcmp(role, "未使用") != 0)
                    ui->text(now);
                else
                    ui->text_disabled(now);
            }

            section(ui, "1P 使用");
            if (seg(ui, "自动##p1", s.p1 == dod_input::DeviceAuto) && s.p1 != dod_input::DeviceAuto)
                request([](Request &r) { r.p1 = dod_input::DeviceAuto; });
            ui->same_line();
            if (seg(ui, "手柄##p1", s.p1 == dod_input::DeviceGamepad) && s.p1 != dod_input::DeviceGamepad)
                request([](Request &r) { r.p1 = dod_input::DeviceGamepad; });
            ui->same_line();
            if (seg(ui, "键盘##p1", s.p1 == dod_input::DeviceKeyboard) && s.p1 != dod_input::DeviceKeyboard)
                request([](Request &r) { r.p1 = dod_input::DeviceKeyboard; });
            std::snprintf(now, sizeof(now), "现在：%s", sourceName(s.p1Source));
            ui->text_disabled(now);

            section(ui, "2P 使用");
            if (seg(ui, "手柄##p2", s.p2 == dod_input::DeviceGamepad) && s.p2 != dod_input::DeviceGamepad)
                request([](Request &r) { r.p2 = dod_input::DeviceGamepad; });
            ui->same_line();
            if (seg(ui, "键盘##p2", s.p2 == dod_input::DeviceKeyboard) && s.p2 != dod_input::DeviceKeyboard)
                request([](Request &r) { r.p2 = dod_input::DeviceKeyboard; });
            ui->same_line();
            if (seg(ui, "不使用##p2", s.p2 == dod_input::DeviceOff) && s.p2 != dod_input::DeviceOff)
                request([](Request &r) { r.p2 = dod_input::DeviceOff; });
            std::snprintf(now, sizeof(now), "现在：%s", s.p2 == dod_input::DeviceOff ? "不使用" : sourceName(s.p2Source));
            ui->text_disabled(now);
            if (s.p2 == dod_input::DeviceKeyboard && !s.keys2Text.empty())
            {
                size_t at = 0;
                while (at < s.keys2Text.size())
                {
                    const size_t end = std::min(s.keys2Text.find('\n', at), s.keys2Text.size());
                    ui->text_disabled(s.keys2Text.substr(at, end - at).c_str());
                    at = end + 1;
                }
            }

            const bool two = std::count_if(s.pads.begin(), s.pads.end(), [](const DodGamepadInfo &p) { return p.slot >= 0; }) >= 2;
            ui->spacing();
            ui->begin_disabled(!two);
            if (seg(ui, "交换第一个和第二个手柄##swap", false))
                request([](Request &r) { r.swap = true; });
            ui->end_disabled();
            ui->spacing();
            ui->text_disabled("双人分屏合作或「特典」双人对战需要 2P 的手柄或键盘。");
            ui->text_disabled("长按 Esc 0.75 秒，或长按 1P 手柄的 START 1 秒，打开本菜单。");
        }

        // Performance line, this PC, diagnostics package (ps2_host_report.h).
        void pageReport(const Pcsx2GsUi *ui)
        {
            pageTitle(ui, "运行信息");
            section(ui, "性能信息");
            const bool on = ps2_host_report::overlay();
            if (seg(ui, "显示##overlay", on) && !on)
                request([](Request &r) { r.overlay = 1; });
            ui->same_line();
            if (seg(ui, "隐藏##overlay", !on) && on)
                request([](Request &r) { r.overlay = 0; });
            ui->text_disabled("在画面左下角显示帧数、EE / GS 占用与渲染倍率，每秒更新");
            const std::string last = ps2_host_report::lastSample();
            if (!last.empty())
                ui->text(last.c_str());

            section(ui, "本机");
            const std::string summary = ps2_host_report::hostSummary();
            size_t at = 0;
            while (at < summary.size())
            {
                const size_t end = std::min(summary.find('\n', at), summary.size());
                ui->text_disabled(summary.substr(at, end - at).c_str());
                at = end + 1;
            }

            section(ui, "诊断包");
            if (seg(ui, "导出诊断包", false))
                request([](Request &r) { r.exportReport = true; });
            const std::string status = ps2_host_report::exportStatus();
            ui->text_disabled(status.empty() ? "保存到 logs 文件夹：日志、设置、显卡与崩溃信息，不含存档" : status.c_str());
            ui->text_disabled("遇到卡顿或闪退时，把这个文件发给开发者");
        }

        void pageExit(const Pcsx2GsUi *ui)
        {
            pageTitle(ui, "退出游戏");
            if (!sidebarUi(ui))
                ui->heading("确定要退出游戏吗？");
            else
                ui->text("确定要退出游戏吗？");
            ui->text_disabled("没有存档的进度将会丢失。");
            ui->spacing();
            // Cancel first: the default focus never exits by a stray Enter / A.
            if (seg(ui, "取消##exit", false))
                setPage(PageMain);
            ui->same_line();
            if (seg(ui, "退出游戏##confirm", true))
                request([](Request &r) { r.exit = true; });
        }

        State copyState()
        {
            std::lock_guard<std::mutex> lock(g_lock);
            return g_state;
        }

        // GS menu tables before version 5 (an older pcsx2gs.dll): one centered panel per page.
        void drawCentered(const Pcsx2GsUi *ui)
        {
            const State s = copyState();
            const int page = g_page.load();
            static const struct { const char *title; float width, height; } kPages[] = {
                {"游戏菜单###dodmenu_main", 420.0f, 360.0f},
                {"画面设置###dodmenu_display", 640.0f, 520.0f},
                {"控制器###dodmenu_controllers", 640.0f, 600.0f},
                {"退出游戏###dodmenu_exit", 440.0f, 200.0f},
                {"运行信息###dodmenu_report", 620.0f, 420.0f},
            };
            const auto &p = kPages[std::clamp(page, 0, 4)];
            int open = 1;
            if (ui->version >= 3u && ui->begin_panel &&
                ui->begin_panel(p.title, &open, p.width, p.height, PCSX2GS_PANEL_CENTER | PCSX2GS_PANEL_FOCUS))
            {
                switch (page)
                {
                case PageDisplay: pageDisplay(ui, s); break;
                case PageControllers: pageControllers(ui, s); break;
                case PageExit: pageExit(ui); break;
                case PageReport: pageReport(ui); break;
                default:
                    ui->text_disabled("游戏仍在进行，菜单打开时游戏收不到按键");
                    if (ui->button("画面设置")) setPage(PageDisplay);
                    if (ui->button("控制器")) setPage(PageControllers);
                    if (ui->button("运行信息")) setPage(PageReport);
                    if (ui->button("退出游戏")) setPage(PageExit);
                    ui->separator();
                    if (ui->button("返回游戏")) request([](Request &r) { r.close = true; });
                    break;
                }
                if (page != PageMain)
                {
                    ui->separator();
                    if (ui->button("返回##back"))
                        setPage(PageMain);
                }
            }
            ui->end_window();
            if (!open)
                request([](Request &r) { r.close = true; });
        }

        void drawSidebar(const Pcsx2GsUi *ui)
        {
            const State s = copyState();
            const double now = clockSeconds();
            const double closingAt = g_closingAt.load();
            const bool closing = closingAt >= 0.0;
            const float shown = closing ? 1.0f - easeOut(now - closingAt) : easeOut(now - g_openedAt.load());
            const int page = g_page.load();
            const float pageShown = page == PageMain ? 0.0f : easeOut(now - g_pageAt.load());
            constexpr float kRail = 300.0f, kPage = 560.0f;

            if (!g_hooks.theme.empty())
                ui->push_theme(g_hooks.theme.data(), static_cast<int>(g_hooks.theme.size()));
            else
                ui->push_theme(nullptr, 0);
            ui->dim(0.5f * shown);
            const float railX = -kRail * (1.0f - shown);
            if (ui->begin_sidebar("##dodmenu_rail", railX, kRail, PCSX2GS_SIDEBAR_RAIL, 1.0f, page == PageMain && !closing))
            {
                ui->rail_cap(g_hooks.title.c_str(), g_hooks.subtitle.c_str());
                if (ui->rail_item("画面设置", "", page == PageDisplay))
                    setPage(PageDisplay);
                if (ui->rail_item("控制器", "", page == PageControllers))
                    setPage(PageControllers);
                if (ui->rail_item("运行信息", "", page == PageReport))
                    setPage(PageReport);
                if (ui->rail_item("退出游戏", "", page == PageExit))
                    setPage(PageExit);
                ui->rail_bottom(1);
                if (ui->rail_item("返回游戏", "", 0))
                    request([](Request &r) { r.close = true; });
            }
            ui->end_window();
            if (page != PageMain)
            {
                // The page slides out from behind the rail's edge and fades in.
                const float x = railX + kRail - 48.0f * (1.0f - pageShown);
                if (ui->begin_sidebar("##dodmenu_page", x, kPage, PCSX2GS_SIDEBAR_CONTENT, pageShown * shown, !closing))
                {
                    switch (page)
                    {
                    case PageDisplay: pageDisplay(ui, s); break;
                    case PageControllers: pageControllers(ui, s); break;
                    case PageReport: pageReport(ui); break;
                    default: pageExit(ui); break;
                    }
                }
                ui->end_window();
            }
            ui->pop_theme();
        }

        void draw(const Pcsx2GsUi *ui, void *)
        {
            if (sidebarUi(ui))
                drawSidebar(ui);
            else
                drawCentered(ui);
        }

        // ---------------------------------------------------------------- window thread

        void openMenu(const char *by)
        {
            {
                std::lock_guard<std::mutex> lock(g_lock);
                g_request = Request{};
            }
            g_page.store(PageMain);
            g_openedAt.store(clockSeconds());
            g_closingAt.store(-1.0);
            g_open.store(true);
            dodpcsx2::setMenu(draw, nullptr);
            std::fprintf(stderr, "[menu] open (%s)\n", by);
        }

        // Slides out first; finishClose() hides it once the slide is over (hostTick).
        void closeMenu()
        {
            if (g_closingAt.load() < 0.0)
                g_closingAt.store(clockSeconds());
        }

        void finishClose()
        {
            g_guard.store(true);
            g_open.store(false);
            g_closingAt.store(-1.0);
            dodpcsx2::setMenu(nullptr, nullptr);
            dodpcsx2::menuInput(0u, 0u, 0.0f); // nothing held when it opens again
            std::fprintf(stderr, "[menu] closed\n");
        }

        void back()
        {
            if (g_page.load() == PageMain)
                closeMenu();
            else
                setPage(PageMain);
        }

        bool borderless() { return IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE); }

        void refreshState()
        {
            State s;
            s.hidden = IsWindowState(FLAG_WINDOW_HIDDEN);
            s.liveMode = g_liveMode;
            s.savedMode = g_savedMode;
            s.windowW = GetScreenWidth();
            s.windowH = GetScreenHeight();
            s.scale = dodpcsx2::scale();
            const int monitor = GetCurrentMonitor();
            const int mw = GetMonitorWidth(monitor), mh = GetMonitorHeight(monitor);
            // The launcher's window sizes that fit this monitor.
            static const int kSizes[][2] = {{640, 480}, {800, 600}, {1024, 768}, {1280, 720}, {1280, 960}, {1600, 900},
                                            {1920, 1080}, {1920, 1440}, {2560, 1440}, {3840, 2160}};
            for (const auto &size : kSizes)
                if (mw <= 0 || mh <= 0 || (size[0] <= mw && size[1] <= mh))
                    s.sizes.emplace_back(size[0], size[1]);
            DodGamepadInfo pads[8];
            const int count = dodGamepadDescribe(pads, 8);
            s.pads.assign(pads, pads + count);
            dodPlayerSources(&s.p1Source, &s.p2Source);
            s.p1 = g_hooks.p1;
            s.p2 = g_hooks.p2;
            s.keys2Text = g_hooks.keys2Text;
            std::lock_guard<std::mutex> lock(g_lock);
            g_state = std::move(s);
        }

        // Window <-> borderless at once (raylib; the GS child window follows the client area). Exclusive fullscreen
        // (DXGI, set when the GS opens) is saved for the next start only, and a game started in it keeps it.
        void setMode(int mode)
        {
            if (IsWindowState(FLAG_WINDOW_HIDDEN))
            {
                std::fprintf(stderr, "[menu] the display mode cannot change in a hidden run\n");
                return;
            }
            g_savedMode = mode;
            save("fullscreen", mode == ModeWindow ? "0" : "1");
            save("fullscreen_mode", mode == ModeBorderless ? "borderless" : "exclusive");
            if (g_liveMode != ModeExclusive)
            {
                const bool wantBorderless = mode != ModeWindow;
                if (wantBorderless != borderless())
                    ToggleBorderlessWindowed();
                g_liveMode = borderless() ? ModeBorderless : ModeWindow;
            }
            std::fprintf(stderr, "[menu] display mode %s (saved), now %s\n", mode == ModeExclusive ? "exclusive" :
                         mode == ModeBorderless ? "borderless" : "window", g_liveMode == ModeExclusive ? "exclusive" :
                         g_liveMode == ModeBorderless ? "borderless" : "window");
        }

        void setWindowSize(int w, int h)
        {
            if (g_liveMode != ModeWindow || borderless() || IsWindowFullscreen())
                return;
            SetWindowSize(w, h);
            const int monitor = GetCurrentMonitor();
            const Vector2 origin = GetMonitorPosition(monitor);
            SetWindowPosition(static_cast<int>(origin.x) + std::max(0, (GetMonitorWidth(monitor) - w) / 2),
                              static_cast<int>(origin.y) + std::max(0, (GetMonitorHeight(monitor) - h) / 2));
            save("window", std::to_string(w) + "x" + std::to_string(h));
            std::fprintf(stderr, "[menu] window %dx%d\n", w, h);
        }

        void applyRequests()
        {
            Request r;
            {
                std::lock_guard<std::mutex> lock(g_lock);
                r = g_request;
                g_request = Request{};
            }
            if (r.scale > 0)
            {
                dodpcsx2::setScale(r.scale);
                std::fprintf(stderr, "[menu] internal resolution %dx (this run only)\n", r.scale);
            }
            if (r.mode >= 0)
                setMode(r.mode);
            if (r.windowW > 0 && r.windowH > 0)
                setWindowSize(r.windowW, r.windowH);
            if (r.p1 >= 0 || r.p2 >= 0)
            {
                if (r.p1 >= 0)
                    g_hooks.p1 = r.p1;
                if (r.p2 >= 0)
                    g_hooks.p2 = r.p2;
                if (g_hooks.setPlayers)
                    g_hooks.setPlayers(g_hooks.p1, g_hooks.p2);
                if (r.p1 >= 0)
                    save("p1_device", deviceName(g_hooks.p1));
                if (r.p2 >= 0)
                    save("p2_device", deviceName(g_hooks.p2));
                std::fprintf(stderr, "[menu] players: 1P %s, 2P %s\n", deviceName(g_hooks.p1), deviceName(g_hooks.p2));
            }
            if (r.swap)
                std::fprintf(stderr, "[menu] swap controllers: %s\n", dodGamepadSwap() ? "done" : "needs two controllers");
            if (r.overlay >= 0)
                ps2_host_report::setOverlayAndSave(r.overlay == 1);
            if (r.exportReport)
            {
                ps2_host_report::exportDiagnostics();
                std::fprintf(stderr, "[menu] diagnostics package requested\n");
            }
            if (r.close)
                closeMenu();
            if (r.exit)
            {
                std::fprintf(stderr, "[menu] exit\n");
                std::fflush(nullptr);
                finishClose();
                if (g_hooks.exit)
                    g_hooks.exit();
                else
                {
#if defined(_WIN32)
                    // Close the window as the user would (WM_CLOSE): the normal shutdown stops the GS thread first.
                    PostMessageW(GetWindowHandle(), 0x0010u /* WM_CLOSE */, 0u, 0);
#endif
                }
            }
        }

        uint32_t menuKeys()
        {
            if (!IsWindowFocused())
                return 0u;
            uint32_t keys = 0u;
            const auto key = [&](int raylibKey, uint32_t bit) { if (IsKeyDown(raylibKey)) keys |= bit; };
            key(KEY_UP, PCSX2GS_KEY_UP);
            key(KEY_DOWN, PCSX2GS_KEY_DOWN);
            key(KEY_LEFT, PCSX2GS_KEY_LEFT);
            key(KEY_RIGHT, PCSX2GS_KEY_RIGHT);
            key(KEY_ENTER, PCSX2GS_KEY_ENTER);
            key(KEY_KP_ENTER, PCSX2GS_KEY_ENTER);
            key(KEY_SPACE, PCSX2GS_KEY_SPACE);
            key(KEY_TAB, PCSX2GS_KEY_TAB);
            key(KEY_LEFT_SHIFT, PCSX2GS_KEY_SHIFT);
            key(KEY_RIGHT_SHIFT, PCSX2GS_KEY_SHIFT);
            return keys; // Escape is the menu's own "back", not ImGui's
        }

        // PS2_HOST_MENU_TEST (see the header): scripted menu use for hidden tests.
        struct TestStep
        {
            double at;
            std::string action, value;
            bool done = false;
        };

        std::vector<TestStep> parseTest()
        {
            std::vector<TestStep> steps;
            const char *v = std::getenv("PS2_HOST_MENU_TEST");
            std::string text = v ? v : "";
            size_t at = 0;
            while (at < text.size())
            {
                const size_t end = std::min(text.find(';', at), text.size());
                const std::string item = text.substr(at, end - at);
                at = end + 1;
                const size_t c1 = item.find(':');
                if (c1 == std::string::npos)
                    continue;
                TestStep step;
                step.at = std::atof(item.substr(0, c1).c_str());
                const size_t c2 = item.find(':', c1 + 1);
                step.action = item.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1);
                if (c2 != std::string::npos)
                    step.value = item.substr(c2 + 1);
                steps.push_back(step);
            }
            return steps;
        }

        void runTest()
        {
            static std::vector<TestStep> steps = parseTest();
            const double now = GetTime();
            for (TestStep &step : steps)
            {
                if (step.done || now < step.at)
                    continue;
                step.done = true;
                std::fprintf(stderr, "[menu] test t=%.2f %s %s\n", now, step.action.c_str(), step.value.c_str());
                const std::string &a = step.action, &v = step.value;
                if (a == "esc_down")
                    g_testEscDown = true;
                else if (a == "esc_up")
                    g_testEscDown = false;
                else if (a == "start_down")
                    g_testStartDown = true;
                else if (a == "start_up")
                    g_testStartDown = false;
                else if (a == "page")
                    setPage(v == "display" ? PageDisplay : v == "controllers" ? PageControllers : v == "exit" ? PageExit
                            : v == "report" ? PageReport : PageMain);
                else if (a == "scale")
                    request([n = std::atoi(v.c_str())](Request &r) { r.scale = n; });
                else if (a == "window")
                {
                    int w = 0, h = 0;
                    if (std::sscanf(v.c_str(), "%dx%d", &w, &h) == 2)
                        request([w, h](Request &r) { r.windowW = w; r.windowH = h; });
                }
                else if (a == "mode")
                    request([m = v == "exclusive" ? 2 : v == "borderless" ? 1 : 0](Request &r) { r.mode = m; });
                else if (a == "p1")
                    request([d = v == "gamepad" ? 1 : v == "keyboard" ? 2 : 0](Request &r) { r.p1 = d; });
                else if (a == "p2")
                    request([d = v == "keyboard" ? 2 : v == "off" ? 3 : 1](Request &r) { r.p2 = d; });
                else if (a == "swap")
                    request([](Request &r) { r.swap = true; });
                else if (a == "overlay")
                    request([on = v == "1"](Request &r) { r.overlay = on ? 1 : 0; });
                else if (a == "export")
                    request([](Request &r) { r.exportReport = true; });
                else if (a == "back")
                    back();
                else if (a == "close")
                    request([](Request &r) { r.close = true; });
                else if (a == "exit")
                    request([](Request &r) { r.exit = true; });
            }
        }

        // The menu draws through the PCSX2 GS only (not with the CPU raster).
        bool usable() { return g_enabled.load(std::memory_order_relaxed) && dodpcsx2::active(); }
    }

    void enable(const Hooks &hooks)
    {
        g_hooks = hooks;
        g_liveMode = g_savedMode = std::clamp(hooks.displayMode, 0, 2);
        g_enabled.store(true);
        refreshState();
        std::fprintf(stderr, "[menu] in-game menu: hold Esc for %.2f s or 1P's START for %.2f s\n", kEscHoldSeconds,
                     kStartHoldSeconds);
    }

    bool enabled() { return g_enabled.load(); }
    bool isOpen() { return g_open.load(std::memory_order_relaxed) || g_guard.load(std::memory_order_relaxed); }
    bool escapeOwned() { return usable(); }
    bool startOwned() { return usable(); }

    bool takeEscapeTap()
    {
        const bool tap = g_escTap;
        g_escTap = false;
        return tap;
    }

    bool takeStartTap()
    {
        const bool tap = g_startTap;
        g_startTap = false;
        return tap;
    }

    void setHostPad(uint32_t padBits, bool start)
    {
        g_pad.store(padBits, std::memory_order_relaxed);
        g_padStart.store(start, std::memory_order_relaxed);
    }

    void hostTick()
    {
        if (!usable())
            return;
        runTest();
        const double now = GetTime();
        const bool esc = (IsWindowFocused() && IsKeyDown(KEY_ESCAPE)) || g_testEscDown;
        const bool start = g_padStart.load(std::memory_order_relaxed) || g_testStartDown;
        const uint32_t pad = g_pad.load(std::memory_order_relaxed);
        // While the F2 cheat panel is shown its Escape closes it: that press neither opens the menu nor reaches the game.
        const bool cheats = dodCheatsMenuOpen();
        if (!g_open.load())
        {
            if (esc)
            {
                if (g_escDownAt < 0.0)
                {
                    g_escDownAt = now;
                    g_escConsumed = cheats;
                }
                if (!g_escConsumed && now - g_escDownAt >= kEscHoldSeconds)
                {
                    g_escConsumed = true;
                    openMenu("Esc");
                }
            }
            else
            {
                if (g_escDownAt >= 0.0 && !g_escConsumed)
                    g_escTap = true; // a short press: the game's own Escape button
                g_escDownAt = -1.0;
                g_escConsumed = false;
            }
            if (start)
            {
                if (g_startDownAt < 0.0)
                {
                    g_startDownAt = now;
                    g_startConsumed = cheats;
                }
                if (!g_startConsumed && !g_open.load() && now - g_startDownAt >= kStartHoldSeconds)
                {
                    g_startConsumed = true;
                    openMenu("START");
                }
            }
            else
            {
                if (g_startDownAt >= 0.0 && !g_startConsumed)
                    g_startTap = true; // a short press: the game's START
                g_startDownAt = -1.0;
                g_startConsumed = false;
            }
        }
        else
        {
            // Escape or B / circle goes back one page, START closes the menu; the hold that opened the menu counts only
            // once released.
            if (!esc)
            {
                g_escConsumed = false;
                g_escDownAt = -1.0;
            }
            else if (!g_prevEsc && !g_escConsumed)
            {
                g_escConsumed = true;
                back();
            }
            if (!start)
            {
                g_startConsumed = false;
                g_startDownAt = -1.0;
            }
            else if (!g_prevStart && !g_startConsumed)
            {
                g_startConsumed = true;
                closeMenu();
            }
            if ((pad & PCSX2GS_PAD_BACK) && !(g_prevPad & PCSX2GS_PAD_BACK))
                back();
        }
        // After closing, the game stays released until the keys and buttons used in the menu are let go.
        if (g_guard.load() && !g_open.load() && !esc && !start && pad == 0u && menuKeys() == 0u)
            g_guard.store(false);
        g_prevEsc = esc;
        g_prevStart = start;
        g_prevPad = pad;
        // The pages' state (controllers via SDL, window, scale): only while they can be seen.
        if (g_open.load())
            refreshState();
        applyRequests();
        if (g_open.load() && g_closingAt.load() >= 0.0 && clockSeconds() - g_closingAt.load() >= kSlideSeconds)
            finishClose();
        if (g_open.load() && g_closingAt.load() < 0.0)
            dodpcsx2::menuInput(menuKeys(), pad & ~static_cast<uint32_t>(PCSX2GS_PAD_BACK), GetMouseWheelMove());
    }
}
