// Host/VM functions PCSX2's GS calls, provided by the port instead of the rest of PCSX2 (docs/GS_PCSX2.md, phase 1).
// Most are empty: no OSD, no dumps, no video capture, no texture replacement yet. PCSX2 is GPL-3; so is this file.
#include "pcsx2gs_host.h"

#include "Config.h"
#include "Counters.h"
#include "GS.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "GS/GSPerfMon.h"
#include "GS/GSCapture.h"
#include "GS/GSDump.h"
#include "GS/GSPng.h"
#include "GS/Renderers/HW/GSTextureReplacements.h"
#include "GSDumpReplayer.h"
#include "Host.h"
#include "ImGui/FullscreenUI.h"
#include "ImGui/ImGuiManager.h"
#include "Memory.h"
#include "MemoryTypes.h"
#include "MTGS.h"
#include "PerformanceMetrics.h"
#include "R5900.h"
#include "VMManager.h"
#include "common/CrashHandler.h"
#include "common/Image.h"
#include "imgui.h"
#include "imgui_internal.h" // [DoD 2026-11-24] the sidebar menu items (NavCursorVisible, item flags)
#include "dod_dante_rank_art.h"
#include "dod_dante_gauge_art.h"
#include "dod_dante_weapon_art.h"
#include "dod_samanosuke_hud_render.h"
#include "GS/DoDDanteHud.h"
#include "imgui_freetype.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

extern unsigned long long g_dodGsField;

namespace
{
    using HudClock = std::chrono::steady_clock;
    constexpr auto HUD_STALE = std::chrono::milliseconds(500);
    constexpr auto HUD_RECEIPT_STALE = std::chrono::milliseconds(100);

    struct DanteHudDisplay
    {
        DodDanteHudSnapshot values;
        DodSamanosukeHudSnapshot samanosuke;
        uint64_t ownership = 0;
        HudClock::time_point updated{}, meleeChanged{}, gunChanged{};
    };

    struct LegacyDanteHud
    {
        DanteHudDisplay display;
        HudClock::time_point hpUpdated{}, rankUpdated{}, weaponUpdated{};
        bool active = false;
        bool hpVisible = false;
    };

    struct DanteHudField
    {
        DanteHudDisplay display;
        bool latched = false;
        bool suppressed = false;
        bool markerHidden = false, markerUsedTail = false;
        uint64_t emblemDraw = 0, borderDraw = 0, fillDraw = 0, secondaryDraw = 0, secondaryLastDraw = 0;
        uint64_t markerDraw = 0;
        uint32_t emblemView = UINT32_MAX, borderView = UINT32_MAX, secondaryView = UINT32_MAX;
        uint32_t borderPalette = 0;
    };

    struct DanteHudSecondaryTail
    {
        uint64_t nextDraw = 0, ownership = 0;
        uint32_t view = UINT32_MAX;
    };

    std::mutex g_danteHudMutex;
    LegacyDanteHud g_legacyHud;
    bool g_snapshotHud = false;
    DanteHudDisplay g_submittedHud;
    DodSamanosukeEquipmentSnapshot g_samanosukeEquipment;
    HudClock::time_point g_samanosukeEquipmentUpdated;
    uint32_t g_samanosukeWeapon = UINT32_MAX, g_samanosukeWeaponSerial = 0;
    HudClock::time_point g_samanosukeWeaponChanged;
    DanteHudField g_hudField;
    DanteHudSecondaryTail g_hudSecondaryTail;
    DanteHudDisplay g_presentHud;
    bool g_hudPresentInProgress = false;
    bool g_hudOsdRendered = false;
    uint64_t g_nextHudOwnership = 0, g_hudReceiptOwnership = 0;
    bool g_hudRendererReady = false;
    HudClock::time_point g_hudReceiptAt{};
    WindowInfo g_window;
    double g_verticalFrequency = 59.94;

    // On-screen text (set_osd), drawn by ImGuiManager::RenderOSD on the GS thread.
    std::mutex g_osdMutex;
    std::string g_osdTop;
    std::string g_osdBottom;
    uint32_t g_osdTopRgba = 0;
    float g_osdTopAlpha = 1.0f;
    ImFont *g_osdFont = nullptr;
    ImFont *g_boldFont = nullptr; // [DoD 2026-11-24] headings of the sidebar menus (version 5); null = the OSD font

    std::string g_textureSerial; // SetTextureFolder: the pack folder's name

    // In-game menu (set_menu / menu_input): drawn by RenderOSD on the GS thread, input applied in NewFrame.
    std::mutex g_menuMutex;
    Pcsx2GsMenuFn g_menuDraw = nullptr;
    void *g_menuUser = nullptr;
    Pcsx2GsMenuInput g_menuInput{};
    float g_menuWheel = 0.0f;

    int UiBeginWindow(const char *title, int *open, float width, float height)
    {
        // Text and window follow the window's size (sized for ~900 lines; never larger than the screen).
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float scale = std::clamp(display.y / 900.0f, 0.7f, 1.8f);
        ImGui::GetStyle().FontScaleMain = scale;
        width = std::min(width * scale, display.x - 24.0f);
        height = std::min(height * scale, display.y - 24.0f);
        ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Appearing);
        ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        bool keep = open ? *open != 0 : true;
        const bool visible = ImGui::Begin(title, open ? &keep : nullptr, ImGuiWindowFlags_NoCollapse);
        if (open)
            *open = keep ? 1 : 0;
        return visible ? 1 : 0;
    }
    int g_sidebarPops = 0; // [DoD 2026-11-24] style vars begin_sidebar left pushed for the next end_window
    void UiEndWindow()
    {
        ImGui::End();
        if (g_sidebarPops > 0)
        {
            ImGui::PopStyleVar(g_sidebarPops);
            g_sidebarPops = 0;
        }
    }
    int UiBeginTabBar(const char *id) { return ImGui::BeginTabBar(id) ? 1 : 0; }
    void UiEndTabBar() { ImGui::EndTabBar(); }
    int UiBeginTab(const char *label) { return ImGui::BeginTabItem(label) ? 1 : 0; }
    void UiEndTab() { ImGui::EndTabItem(); }
    void UiText(const char *text) { ImGui::TextUnformatted(text ? text : ""); }
    void UiTextWrapped(const char *text) { ImGui::TextWrapped("%s", text ? text : ""); }
    void UiTextDisabled(const char *text) { ImGui::TextDisabled("%s", text ? text : ""); }
    void UiTextColored(uint32_t rgba, const char *text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(rgba));
        ImGui::TextUnformatted(text ? text : "");
        ImGui::PopStyleColor();
    }
    void UiHeading(const char *text)
    {
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.35f);
        ImGui::TextUnformatted(text ? text : "");
        ImGui::PopFont();
    }
    int UiCheckbox(const char *label, int *value)
    {
        bool checked = value && *value != 0;
        const bool changed = ImGui::Checkbox(label, &checked);
        if (value)
            *value = checked ? 1 : 0;
        return changed ? 1 : 0;
    }
    int UiButton(const char *label) { return ImGui::Button(label) ? 1 : 0; }
    void UiSameLine() { ImGui::SameLine(); }
    void UiSeparator() { ImGui::Separator(); }
    void UiSpacing() { ImGui::Spacing(); }
    int UiBeginChild(const char *id, float width, float height)
    {
        return ImGui::BeginChild(id, ImVec2(width, height), ImGuiChildFlags_Borders) ? 1 : 0;
    }
    void UiEndChild() { ImGui::EndChild(); }
    void UiPushId(int id) { ImGui::PushID(id); }
    void UiPopId() { ImGui::PopID(); }
    int UiCombo(const char *label, int *current, const char *const *items, int count)
    {
        int value = current ? *current : 0;
        const bool changed = ImGui::Combo(label, &value, items, count);
        if (current)
            *current = value;
        return changed ? 1 : 0;
    }
    int UiRadio(const char *label, int active) { return ImGui::RadioButton(label, active != 0) ? 1 : 0; }
    int UiSmallButton(const char *label) { return ImGui::SmallButton(label) ? 1 : 0; }
    void UiSeparatorText(const char *text) { ImGui::SeparatorText(text ? text : ""); }
    void UiIndent() { ImGui::Indent(); }
    void UiUnindent() { ImGui::Unindent(); }
    void UiSetNextWidth(float width)
    {
        if (width > 0.0f)
            ImGui::SetNextItemWidth(width * ImGui::GetStyle().FontScaleMain);
    }
    void UiBeginDisabled(int disabled) { ImGui::BeginDisabled(disabled != 0); }
    void UiEndDisabled() { ImGui::EndDisabled(); }

    // [DoD] A panel docked at the left or right edge (the F2 cheat menu): sized as UiBeginWindow (the window's height
    // decides the scale, whatever the resolution, DPI or fullscreen mode), placed 2 % in from the edge and centered
    // vertically when it appears; the user may still move it.
    int UiBeginPanel(const char *title, int *open, float width, float height, uint32_t flags)
    {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float scale = std::clamp(display.y / 900.0f, 0.7f, 1.8f);
        ImGui::GetStyle().FontScaleMain = scale;
        width = std::min(width * scale, display.x - 24.0f);
        height = std::min(height * scale, display.y - 24.0f);
        const bool left = (flags & PCSX2GS_PANEL_LEFT) != 0;
        const float margin = std::max(12.0f, display.x * 0.02f);
        ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Appearing);
        if (flags & PCSX2GS_PANEL_CENTER)
            ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        else
            ImGui::SetNextWindowPos(ImVec2(left ? margin : display.x - margin, display.y * 0.5f), ImGuiCond_Appearing,
                                    ImVec2(left ? 0.0f : 1.0f, 0.5f));
        if (flags & PCSX2GS_PANEL_FOCUS)
            ImGui::SetNextWindowFocus();
        bool keep = open ? *open != 0 : true;
        const bool visible = ImGui::Begin(title, open ? &keep : nullptr, ImGuiWindowFlags_NoCollapse);
        if (open)
            *open = keep ? 1 : 0;
        return visible ? 1 : 0;
    }
    void UiTooltip(const char *text)
    {
        if (text && *text && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_ForTooltip) &&
            ImGui::BeginTooltip())
        {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    int UiButtonWide(const char *label, float height)
    {
        const float h = height > 0.0f ? height * ImGui::GetStyle().FontScaleMain : 0.0f;
        return ImGui::Button(label, ImVec2(-FLT_MIN, h)) ? 1 : 0;
    }

    // [DoD 2026-11-24, from the Ultraman port's GS] Version 5: sidebar menus in the port's look (the in-game menu, ps2_host_menu.cpp). Colors come from
    // push_theme; the defaults are a neutral dark set. Sizes are 900-line units like UiBeginWindow.
    ImU32 g_theme[PCSX2GS_THEME_COUNT] = {
        IM_COL32(222, 224, 228, 255), IM_COL32(170, 174, 182, 255), IM_COL32(20, 22, 28, 255), IM_COL32(80, 84, 94, 255),
        IM_COL32(70, 120, 210, 255), IM_COL32(40, 70, 140, 255), IM_COL32(28, 30, 36, 255), IM_COL32(12, 13, 16, 255),
        IM_COL32(36, 38, 46, 255), IM_COL32(64, 68, 80, 255), IM_COL32(236, 238, 242, 255), IM_COL32(140, 146, 158, 255),
        IM_COL32(90, 170, 255, 255)};
    int g_themePushed = 0;
    float g_sidebarAlpha = 1.0f;
    bool g_sidebarFirst = false; // the next item is the panel's first: its default focus

    float MenuScale()
    {
        return std::clamp(ImGui::GetIO().DisplaySize.y / 900.0f, 0.7f, 1.8f);
    }

    ImU32 Faded(ImU32 color, float alpha)
    {
        const ImU32 a = static_cast<ImU32>(((color >> IM_COL32_A_SHIFT) & 0xFFu) * std::clamp(alpha, 0.0f, 1.0f));
        return (color & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
    }

    ImU32 Theme(int slot)
    {
        return Faded(g_theme[slot], g_sidebarAlpha);
    }

    ImFont *BoldFont()
    {
        return g_boldFont ? g_boldFont : ImGui::GetFont();
    }

    void UiPushTheme(const uint32_t *colors, int count)
    {
        for (int i = 0; colors && i < std::min(count, static_cast<int>(PCSX2GS_THEME_COUNT)); ++i)
            g_theme[i] = colors[i];
        ImGui::PushStyleColor(ImGuiCol_Text, g_theme[PCSX2GS_THEME_INK]);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, g_theme[PCSX2GS_THEME_INK_DIM]);
        ImGui::PushStyleColor(ImGuiCol_Separator, g_theme[PCSX2GS_THEME_HAIR]);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, g_theme[PCSX2GS_THEME_HAIR]);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, g_theme[PCSX2GS_THEME_INK_DIM]);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32(0, 0, 0, 0)); // the widgets below draw their own focus
        g_themePushed = 7;
    }

    void UiPopTheme()
    {
        ImGui::PopStyleColor(g_themePushed);
        g_themePushed = 0;
    }

    void UiDim(float alpha)
    {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), display, IM_COL32(0, 0, 0, static_cast<int>(255 * std::clamp(alpha, 0.0f, 1.0f))));
    }

    int UiBeginSidebar(const char *id, float x, float width, uint32_t style, float alpha, int focus)
    {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float scale = MenuScale();
        ImGui::GetStyle().FontScaleMain = scale;
        const float w = std::min(width * scale, display.x);
        ImGui::SetNextWindowPos(ImVec2(x * scale, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(w, display.y), ImGuiCond_Always);
        if (focus)
            ImGui::SetNextWindowFocus();
        g_sidebarAlpha = std::clamp(alpha, 0.0f, 1.0f);
        g_sidebarFirst = true;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(26.0f * scale, 22.0f * scale));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, g_sidebarAlpha);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f * scale, 10.0f * scale));
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoBackground;
        const bool visible = ImGui::Begin(id, nullptr, flags);
        ImGui::PopStyleVar(3); // padding, border and rounding are taken at Begin; alpha and spacing stay for the items
        g_sidebarPops = 2;
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetWindowPos();
        const ImVec2 b(a.x + ImGui::GetWindowSize().x, a.y + ImGui::GetWindowSize().y);
        if (style == PCSX2GS_SIDEBAR_RAIL)
        {
            dl->AddRectFilledMultiColor(a, b, Theme(PCSX2GS_THEME_RAIL_TOP), Theme(PCSX2GS_THEME_RAIL_TOP),
                                        Theme(PCSX2GS_THEME_RAIL_BOTTOM), Theme(PCSX2GS_THEME_RAIL_BOTTOM));
            dl->AddRectFilled(ImVec2(b.x - 5.0f * scale, a.y), b, Theme(PCSX2GS_THEME_ACCENT));
        }
        else
        {
            dl->AddRectFilledMultiColor(a, b, Theme(PCSX2GS_THEME_GROUND_TOP), Theme(PCSX2GS_THEME_GROUND_TOP),
                                        Theme(PCSX2GS_THEME_GROUND_BOTTOM), Theme(PCSX2GS_THEME_GROUND_BOTTOM));
            dl->AddRectFilled(ImVec2(b.x - 1.0f * scale, a.y), b, Theme(PCSX2GS_THEME_HAIR));
        }
        return visible ? 1 : 0;
    }

    void UiRailCap(const char *title, const char *subtitle)
    {
        const float scale = MenuScale();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetWindowPos();
        const float w = ImGui::GetWindowSize().x - 5.0f * scale;
        const float h = 118.0f * scale;
        dl->AddRectFilledMultiColor(a, ImVec2(a.x + w, a.y + h), Theme(PCSX2GS_THEME_GROUND_TOP), Theme(PCSX2GS_THEME_GROUND_TOP),
                                    Theme(PCSX2GS_THEME_GROUND_BOTTOM), Theme(PCSX2GS_THEME_GROUND_BOTTOM));
        dl->AddRectFilled(ImVec2(a.x, a.y + h - 4.0f * scale), ImVec2(a.x + w + 5.0f * scale, a.y + h), Theme(PCSX2GS_THEME_ACCENT));
        const float pad = 26.0f * scale;
        // Text that is wider than the cap gets smaller (down to 60 %) instead of running past the rail's edge.
        const auto fitted = [&](ImFont *font, float size, const char *text) {
            const float width = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
            const float room = w - 2.0f * pad;
            return width > room && width > 0.0f ? std::max(size * 0.6f, size * room / width) : size;
        };
        const char *t = title ? title : "";
        dl->AddText(BoldFont(), fitted(BoldFont(), 26.0f * scale, t), ImVec2(a.x + pad, a.y + 30.0f * scale), Theme(PCSX2GS_THEME_INK), t);
        if (subtitle && *subtitle)
            dl->AddText(ImGui::GetFont(), fitted(ImGui::GetFont(), 12.0f * scale, subtitle), ImVec2(a.x + pad, a.y + 66.0f * scale),
                        Theme(PCSX2GS_THEME_INK_DIM), subtitle);
        ImGui::SetCursorScreenPos(ImVec2(a.x + pad, a.y + h + 22.0f * scale));
    }

    // A button-sized invisible item that takes keyboard / controller navigation; draw() paints it.
    // focused: the panel's current item; ring: it is shown for keyboard / controller navigation (not the mouse).
    bool NavItem(const char *id, ImVec2 size, bool &hovered, bool &focused, bool &ring)
    {
        const bool clicked = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
        if (g_sidebarFirst)
        {
            ImGui::SetItemDefaultFocus(); // a panel that appears with the focus starts on its first item
            g_sidebarFirst = false;
        }
        hovered = ImGui::IsItemHovered();
        focused = ImGui::IsItemFocused();
        ring = focused && ImGui::GetCurrentContext()->NavCursorVisible;
        return clicked;
    }

    int UiRailItem(const char *label, const char *sublabel, int selected)
    {
        const float scale = MenuScale();
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - 5.0f * scale;
        const ImVec2 size(right - start.x, 56.0f * scale);
        bool hovered = false, focused = false, ring = false;
        const bool clicked = NavItem(label, size, hovered, focused, ring);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 a(start.x - 12.0f * scale, start.y), b(right, start.y + size.y);
        const bool band = selected || focused;
        if (band)
            dl->AddRectFilled(a, b, Theme(PCSX2GS_THEME_ACCENT), size.y * 0.5f, ImDrawFlags_RoundCornersLeft);
        else if (hovered)
            dl->AddRectFilled(a, b, Faded(Theme(PCSX2GS_THEME_RAIL_INK), 0.10f), size.y * 0.5f, ImDrawFlags_RoundCornersLeft);
        if (ring && !selected)
            dl->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), Theme(PCSX2GS_THEME_FOCUS), size.y * 0.5f,
                        2.0f * scale, ImDrawFlags_RoundCornersLeft);
        const ImU32 ink = band ? Theme(PCSX2GS_THEME_INK) : Theme(PCSX2GS_THEME_RAIL_INK);
        const ImU32 soft = band ? Faded(Theme(PCSX2GS_THEME_INK), 0.8f) : Theme(PCSX2GS_THEME_RAIL_INK_SOFT);
        const char *end = ImGui::FindRenderedTextEnd(label);
        // [DoD 2026-11-24] Without a sub-label the label sits in the middle of the band.
        const float labelY = (sublabel && *sublabel) ? start.y + 8.0f * scale : start.y + (size.y - 18.0f * scale) * 0.5f;
        dl->AddText(BoldFont(), 18.0f * scale, ImVec2(start.x + 10.0f * scale, labelY), ink, label, end);
        if (sublabel && *sublabel)
            dl->AddText(ImGui::GetFont(), 11.0f * scale, ImVec2(start.x + 10.0f * scale, start.y + 33.0f * scale), soft, sublabel);
        return clicked ? 1 : 0;
    }

    void UiRailBottom(int count)
    {
        const float scale = MenuScale();
        const float bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y - 26.0f * scale;
        const float y = bottom - count * (56.0f * scale + ImGui::GetStyle().ItemSpacing.y);
        if (y > ImGui::GetCursorScreenPos().y)
            ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, y));
    }

    void BoldText(const char *text, float size, ImU32 color)
    {
        ImGui::PushFont(BoldFont(), size);
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(text ? text : "");
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }

    void UiPageTitle(const char *text)
    {
        ImGui::Dummy(ImVec2(0.0f, 18.0f * MenuScale()));
        BoldText(text, 30.0f, Theme(PCSX2GS_THEME_INK));
        ImGui::Dummy(ImVec2(0.0f, 6.0f * MenuScale()));
    }

    void UiSection(const char *text)
    {
        ImGui::Dummy(ImVec2(0.0f, 8.0f * MenuScale()));
        BoldText(text, 17.0f, Theme(PCSX2GS_THEME_INK));
    }

    int UiSegment(const char *label, int selected)
    {
        const float scale = MenuScale();
        const char *end = ImGui::FindRenderedTextEnd(label);
        const float fontSize = 15.0f * scale;
        const ImVec2 text = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label, end);
        const ImVec2 size(std::max(76.0f * scale, text.x + 36.0f * scale), 40.0f * scale);
        const ImVec2 a = ImGui::GetCursorScreenPos();
        bool hovered = false, focused = false, ring = false;
        const bool clicked = NavItem(label, size, hovered, focused, ring);
        const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
        const float fade = disabled ? 0.45f : 1.0f;
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 b(a.x + size.x, a.y + size.y);
        if (selected)
            dl->AddRectFilledMultiColor(a, b, Faded(Theme(PCSX2GS_THEME_ACCENT), fade), Faded(Theme(PCSX2GS_THEME_ACCENT), fade),
                                        Faded(Theme(PCSX2GS_THEME_ACCENT_DEEP), fade), Faded(Theme(PCSX2GS_THEME_ACCENT_DEEP), fade));
        else
        {
            dl->AddRectFilled(a, b, Faded(hovered ? Theme(PCSX2GS_THEME_HAIR) : Theme(PCSX2GS_THEME_RAISED), fade), 3.0f * scale);
            dl->AddRect(a, b, Faded(Theme(PCSX2GS_THEME_HAIR), fade), 3.0f * scale, 1.0f * scale);
        }
        if (ring)
            dl->AddRect(ImVec2(a.x - 3.0f * scale, a.y - 3.0f * scale), ImVec2(b.x + 3.0f * scale, b.y + 3.0f * scale),
                        Theme(PCSX2GS_THEME_FOCUS), 4.0f * scale, 2.0f * scale);
        dl->AddText(ImGui::GetFont(), fontSize, ImVec2(a.x + (size.x - text.x) * 0.5f, a.y + (size.y - text.y) * 0.5f),
                    Faded(Theme(PCSX2GS_THEME_INK), fade), label, end);
        return clicked && !disabled ? 1 : 0;
    }

    const Pcsx2GsUi g_ui = {5u, UiBeginWindow, UiEndWindow, UiBeginTabBar, UiEndTabBar, UiBeginTab, UiEndTab, UiText,
                            UiTextWrapped, UiTextDisabled, UiTextColored, UiHeading, UiCheckbox, UiButton, UiSameLine,
                            UiSeparator, UiSpacing, UiBeginChild, UiEndChild, UiPushId, UiPopId, UiCombo, UiRadio,
                            UiSmallButton, UiSeparatorText, UiIndent, UiUnindent, UiSetNextWidth, UiBeginDisabled,
                            UiEndDisabled, UiBeginPanel, UiTooltip, UiButtonWide, UiPushTheme, UiPopTheme, UiDim,
                            UiBeginSidebar, UiRailCap, UiRailItem, UiRailBottom, UiPageTitle, UiSection, UiSegment};

    // The menu's look: ImGui's dark style with the launcher's red.
    void ApplyMenuStyle()
    {
        ImGui::StyleColorsDark();
        ImGuiStyle &style = ImGui::GetStyle();
        style.WindowRounding = 4.0f;
        style.FrameRounding = 3.0f;
        style.TabRounding = 3.0f;
        style.WindowPadding = ImVec2(16.0f, 14.0f);
        style.ItemSpacing = ImVec2(10.0f, 8.0f);
        ImVec4 *colors = style.Colors;
        const ImVec4 red(0.79f, 0.12f, 0.09f, 1.0f), redHot(0.89f, 0.20f, 0.16f, 1.0f), redDark(0.45f, 0.07f, 0.05f, 1.0f);
        colors[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.07f, 0.08f, 0.94f);
        colors[ImGuiCol_TitleBg] = colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.12f, 0.06f, 0.05f, 1.0f);
        colors[ImGuiCol_TitleBgActive] = redDark;
        colors[ImGuiCol_Tab] = ImVec4(0.18f, 0.10f, 0.09f, 1.0f);
        colors[ImGuiCol_TabHovered] = redHot;
        colors[ImGuiCol_TabSelected] = red;
        colors[ImGuiCol_Button] = ImVec4(0.30f, 0.31f, 0.33f, 1.0f);
        colors[ImGuiCol_ButtonHovered] = redHot;
        colors[ImGuiCol_ButtonActive] = red;
        colors[ImGuiCol_CheckMark] = redHot;
        colors[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.14f, 0.16f, 1.0f);
        colors[ImGuiCol_FrameBgHovered] = ImVec4(0.24f, 0.12f, 0.11f, 1.0f);
        colors[ImGuiCol_Header] = ImVec4(0.30f, 0.09f, 0.07f, 1.0f);
        colors[ImGuiCol_HeaderHovered] = redHot;
        colors[ImGuiCol_NavCursor] = ImVec4(0.91f, 0.75f, 0.16f, 1.0f);
    }

    // The latest menu input as ImGui events (ImGui drops the ones that repeat the current state).
    void ApplyMenuInput()
    {
        Pcsx2GsMenuInput input;
        float wheel;
        bool active;
        {
            std::lock_guard<std::mutex> lock(g_menuMutex);
            input = g_menuInput;
            wheel = g_menuWheel;
            g_menuWheel = 0.0f;
            active = g_menuDraw != nullptr;
        }
        ImGuiIO &io = ImGui::GetIO();
        if (!active)
            input = Pcsx2GsMenuInput{-FLT_MAX, -FLT_MAX};
        io.AddMousePosEvent(input.mouse_x, input.mouse_y);
        for (int button = 0; button < 3; ++button)
            io.AddMouseButtonEvent(button, (input.mouse_buttons >> button) & 1u);
        if (wheel != 0.0f)
            io.AddMouseWheelEvent(0.0f, wheel);
        const auto key = [&](ImGuiKey imguiKey, uint32_t bits, uint32_t bit) { io.AddKeyEvent(imguiKey, (bits & bit) != 0u); };
        key(ImGuiKey_UpArrow, input.keys, PCSX2GS_KEY_UP);
        key(ImGuiKey_DownArrow, input.keys, PCSX2GS_KEY_DOWN);
        key(ImGuiKey_LeftArrow, input.keys, PCSX2GS_KEY_LEFT);
        key(ImGuiKey_RightArrow, input.keys, PCSX2GS_KEY_RIGHT);
        key(ImGuiKey_Enter, input.keys, PCSX2GS_KEY_ENTER);
        key(ImGuiKey_Space, input.keys, PCSX2GS_KEY_SPACE);
        key(ImGuiKey_Escape, input.keys, PCSX2GS_KEY_ESCAPE);
        key(ImGuiKey_Tab, input.keys, PCSX2GS_KEY_TAB);
        key(ImGuiMod_Shift, input.keys, PCSX2GS_KEY_SHIFT);
        key(ImGuiMod_Ctrl, input.keys, PCSX2GS_KEY_CTRL);
        key(ImGuiKey_GamepadDpadUp, input.pad, PCSX2GS_PAD_UP);
        key(ImGuiKey_GamepadDpadDown, input.pad, PCSX2GS_PAD_DOWN);
        key(ImGuiKey_GamepadDpadLeft, input.pad, PCSX2GS_PAD_LEFT);
        key(ImGuiKey_GamepadDpadRight, input.pad, PCSX2GS_PAD_RIGHT);
        key(ImGuiKey_GamepadFaceDown, input.pad, PCSX2GS_PAD_ACCEPT);
        key(ImGuiKey_GamepadFaceRight, input.pad, PCSX2GS_PAD_BACK);
        key(ImGuiKey_GamepadL1, input.pad, PCSX2GS_PAD_L1);
        key(ImGuiKey_GamepadR1, input.pad, PCSX2GS_PAD_R1);
    }
}

void pcsx2gs::SetMenu(Pcsx2GsMenuFn draw, void *user)
{
    std::lock_guard<std::mutex> lock(g_menuMutex);
    g_menuDraw = draw;
    g_menuUser = user;
}

void pcsx2gs::MenuInput(const Pcsx2GsMenuInput *input)
{
    if (!input)
        return;
    std::lock_guard<std::mutex> lock(g_menuMutex);
    g_menuWheel += input->wheel;
    g_menuInput = *input;
}

void pcsx2gs::SetOsd(const char *top, uint32_t topRgba, float topAlpha, const char *bottom)
{
    std::lock_guard<std::mutex> lock(g_osdMutex);
    g_osdTop = top ? top : "";
    g_osdBottom = bottom ? bottom : "";
    g_osdTopRgba = topRgba;
    g_osdTopAlpha = std::clamp(topAlpha, 0.0f, 1.0f);
}

void pcsx2gs::SetRenderWindow(const WindowInfo &window)
{
    g_window = window;
}

void pcsx2gs::SetFolders(const std::string &resources, const std::string &cache)
{
    EmuFolders::Resources = resources;
    EmuFolders::Cache = cache;
}

void pcsx2gs::SetTextureFolder(const std::string &folder)
{
    std::filesystem::path path(folder);
    while (!path.empty() && !path.has_filename())
        path = path.parent_path();
    if (path.filename() == "replacements")
        path = path.parent_path();
    EmuFolders::Textures = path.parent_path().string();
    g_textureSerial = path.filename().string();
}

void pcsx2gs::SetVerticalFrequency(double hz)
{
    g_verticalFrequency = hz;
}

// --- configuration and emulator state the GS reads ---
Pcsx2Config EmuConfig;
bool FMVstarted = false;
alignas(16) cpuRegistersPack _cpuRegistersPack;
alignas(__pagealignsize) u8 eeHw[Ps2MemSize::Hardware];

namespace EmuFolders
{
    std::string Cache;
    std::string Logs;
    std::string Resources;
    std::string Snapshots;
    std::string Textures;
    std::string Videos;
}

Pcsx2Config::Pcsx2Config()
{
    bitset = 0;
}

Pcsx2Config::PadOptions::PadOptions()
{
    bitset = 0;
}

double GetVerticalFrequency()
{
    return g_verticalFrequency;
}

const char *ReportVideoMode()
{
    return "NTSC";
}

const char *ReportInterlaceMode()
{
    return "Progressive";
}

// The software renderer's JIT code lives in PCSX2's code reservation; here only that part (64 MB) exists.
u8 *SysMemory::GetCodePtr(size_t offset)
{
    static u8 *base = static_cast<u8 *>(
        VirtualAlloc(nullptr, HostMemoryMap::SWrecSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!base || offset < HostMemoryMap::SWrecOffset || offset > HostMemoryMap::SWrecOffset + HostMemoryMap::SWrecSize)
        return nullptr;
    return base + (offset - HostMemoryMap::SWrecOffset);
}

// --- Host ---
std::string_view Host::TranslateToStringView(const std::string_view context, const std::string_view msg)
{
    return msg;
}

std::string Host::TranslateToString(const std::string_view context, const std::string_view msg)
{
    return std::string(msg);
}

void Host::AddKeyedOSDMessage(std::string key, std::string message, float duration)
{
    std::fprintf(stderr, "[pcsx2-gs] %s\n", message.c_str());
}

void Host::AddIconOSDMessage(std::string key, const char *icon, const std::string_view message, float duration)
{
    std::fprintf(stderr, "[pcsx2-gs] %.*s\n", static_cast<int>(message.size()), message.data());
}

void Host::ReportErrorAsync(const std::string_view title, const std::string_view message)
{
    std::fprintf(stderr, "[pcsx2-gs] %.*s: %.*s\n", static_cast<int>(title.size()), title.data(), static_cast<int>(message.size()),
                 message.data());
}

void Host::RunOnCPUThread(std::function<void()> function, bool block)
{
    function();
}

bool Host::GetBaseBoolSettingValue(const char *section, const char *key, bool default_value)
{
    return default_value;
}

// [DoD] exclusive_fullscreen=1 (Bridge.cpp): DXGI exclusive fullscreen in the desktop's own mode of the monitor the
// window is on, so the display's resolution and refresh rate never change.
bool g_dodExclusiveFullscreen = false;

namespace
{
    std::string DesktopFullscreenMode()
    {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        const HMONITOR monitor = MonitorFromWindow(static_cast<HWND>(g_window.window_handle), MONITOR_DEFAULTTOPRIMARY);
        if (!GetMonitorInfoW(monitor, &info) || !EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode))
            return {};
        char text[64];
        std::snprintf(text, sizeof(text), "%lu x %lu @ %lu hz", mode.dmPelsWidth, mode.dmPelsHeight, mode.dmDisplayFrequency);
        std::fprintf(stderr, "[fullscreen] exclusive in the desktop mode %s\n", text);
        return text;
    }
}

std::string Host::GetStringSettingValue(const char *section, const char *key, const char *default_value)
{
    if (g_dodExclusiveFullscreen && std::strcmp(section, "EmuCore/GS") == 0 && std::strcmp(key, "FullscreenMode") == 0)
        return DesktopFullscreenMode();
    return default_value ? default_value : "";
}

std::optional<WindowInfo> Host::AcquireRenderWindow(bool recreate_window)
{
    return g_window;
}

void Host::BeginPresentFrame()
{
}

void Host::ReleaseRenderWindow()
{
}

bool Host::IsFullscreen()
{
    return g_dodExclusiveFullscreen;
}

void Host::SetFullscreen(bool enabled)
{
}

// --- VM / GS thread ---
bool VMManager::HasValidVM()
{
    return true;
}

// The texture replacement folder is <EmuFolders::Textures>/<serial>/replacements; with SetTextureFolder the serial is
// the name of the folder given (a pack folder named anything, e.g. kept beside PCSX2's own).
std::string VMManager::GetDiscSerial()
{
    return g_textureSerial.empty() ? std::string("SLPM-66275") : g_textureSerial; // [DoD]
}

std::string VMManager::GetTitle(bool prefer_en)
{
    return "Shin Onimusha: Dawn of Dreams"; // [DoD]
}

u32 VMManager::GetDiscCRC()
{
    return 0u;
}

const std::vector<u32> &VMManager::Internal::GetSoftwareRendererProcessorList()
{
    static const std::vector<u32> none;
    return none;
}

void MTGS::WaitGS(bool syncRegs, bool weakWait, bool isMTVU)
{
}

void MTGS::RunOnGSThread(AsyncCallType func)
{
    func();
}

void MTGS::ApplySettings()
{
}

void MTGS::ToggleSoftwareRendering()
{
}

bool GSDumpReplayer::IsReplayingDump()
{
    return false;
}

bool GSDumpReplayer::IsRunner()
{
    return false;
}

void GSDumpReplayer::RenderUI()
{
}

void GSDumpReplayer::UpdateGSStats()
{
}

void CrashHandler::WriteDumpForCaller()
{
}

// --- performance metrics ---
void PerformanceMetrics::Update(bool gs_register_write, bool fb_blit, bool is_skipping_present)
{
}

void PerformanceMetrics::OnGPUPresent(float gpu_time, u64 vs_invocations, u64 ps_invocations)
{
}

void PerformanceMetrics::SetGSSWThreadCount(u32 count)
{
}

void PerformanceMetrics::SetGSSWThread(u32 index, Threading::ThreadHandle thread)
{
}

PerformanceMetrics::InternalFPSMethod PerformanceMetrics::GetInternalFPSMethod()
{
    return InternalFPSMethod::None;
}

void PerformanceMetrics::StartSavingMetrics(u32 seconds)
{
}

bool PerformanceMetrics::IsSavingMetrics()
{
    return false;
}

void PerformanceMetrics::DumpSavedMetrics()
{
}

// --- ImGui: the devices draw ImGui's lists at every present, so a context and a frame must exist. No OSD yet: the
// lists stay empty (ImGuiManager.cpp of PCSX2 also loads its fonts, styles and the OSD, left out here).
static void SetDanteHudRendererReady(bool ready)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    g_hudRendererReady = ready;
    if (!ready)
    {
        g_hudReceiptAt = {};
        g_presentHud = {};
        g_hudSecondaryTail = {};
    }
}

bool ImGuiManager::Initialize()
{
    if (!ImGui::GetCurrentContext())
    {
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures |
                           ImGuiBackendFlags_HasGamepad;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        ApplyMenuStyle();
        io.DisplayFramebufferScale = ImVec2(1, 1);
        // The OSD font: PCSX2's Roboto when resources/fonts has it, else ImGui's built-in one.
        const std::string roboto = EmuFolders::Resources + "/fonts/Roboto-Regular.ttf";
        g_osdFont = GetFileAttributesA(roboto.c_str()) != INVALID_FILE_ATTRIBUTES ? io.Fonts->AddFontFromFileTTF(roboto.c_str(), 20.0f) : nullptr;
        if (!g_osdFont)
            g_osdFont = io.Fonts->AddFontDefault();
        // [DoD] Chinese / Japanese text (the F2 cheat menu): the first CJK font Windows has, merged into the one above
        // (glyphs are loaded when first drawn). Without any, those characters show as boxes.
        wchar_t windows[MAX_PATH] = {};
        if (GetWindowsDirectoryW(windows, MAX_PATH))
        {
            static const wchar_t *const kCjkFonts[] = {L"msyh.ttc", L"msjh.ttc", L"simhei.ttf", L"simsun.ttc", L"meiryo.ttc", L"msgothic.ttc"};
            for (const wchar_t *name : kCjkFonts)
            {
                const std::filesystem::path path = std::filesystem::path(windows) / L"Fonts" / name;
                std::error_code ec;
                if (!std::filesystem::exists(path, ec))
                    continue;
                ImFontConfig config;
                config.MergeMode = true;
                const std::u8string utf8 = path.u8string();
                if (io.Fonts->AddFontFromFileTTF(reinterpret_cast<const char *>(utf8.c_str()), 20.0f, &config))
                    break;
            }
            // [DoD 2026-11-24] Bold headings of the sidebar menus: the system's bold YaHei (Latin and CJK), else the font
            // above.
            static const wchar_t *const kBoldFonts[] = {L"msyhbd.ttc", L"msjhbd.ttc", L"simhei.ttf"};
            for (const wchar_t *name : kBoldFonts)
            {
                const std::filesystem::path path = std::filesystem::path(windows) / L"Fonts" / name;
                std::error_code ec;
                if (!std::filesystem::exists(path, ec))
                    continue;
                const std::u8string utf8 = path.u8string();
                if ((g_boldFont = io.Fonts->AddFontFromFileTTF(reinterpret_cast<const char *>(utf8.c_str()), 20.0f)))
                    break;
            }
        }
    }
    WindowResized();
    NewFrame();
    return true;
}

void ImGuiManager::Shutdown(bool clear_state)
{
    SetDanteHudRendererReady(false);
    if (ImGui::GetCurrentContext())
        ImGui::DestroyContext();
}

void ImGuiManager::WindowResized()
{
    const bool hasContext = ImGui::GetCurrentContext() != nullptr;
    if (hasContext)
        ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(std::max(1u, g_window.surface_width)),
                                            static_cast<float>(std::max(1u, g_window.surface_height)));
    // Called by Initialize too, once the DX11 device and context exist.
    SetDanteHudRendererReady(hasContext && g_gs_device && g_gs_device->GetRenderAPI() == RenderAPI::D3D11);
}

void ImGuiManager::RequestScaleUpdate()
{
}

void ImGuiManager::ReloadFonts()
{
}

void ImGuiManager::NewFrame()
{
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ApplyMenuInput();
    ImGui::NewFrame();
}

void ImGuiManager::SkipFrame()
{
    ImGui::EndFrame();
    NewFrame();
}

// The port's overlays (the host loop draws them with raylib under its own GS): a message box at the top left
// (save-state messages, notes) and the F3 FPS line at the bottom left, sized like the raylib ones.
std::atomic<bool> pcsx2gs::DanteHudFastEnabled{false};

static void UpdateDanteHudFastFlag()
{
    const bool submitted = g_snapshotHud ? g_submittedHud.values.visible != 0 :
        g_legacyHud.active && g_legacyHud.hpVisible && g_legacyHud.display.values.visible != 0;
    pcsx2gs::DanteHudFastEnabled.store(submitted || g_hudField.display.values.visible != 0, std::memory_order_relaxed);
}

static DanteHudDisplay PendingDanteHud(HudClock::time_point now)
{
    if (g_snapshotHud)
        return now - g_submittedHud.updated < HUD_STALE ? g_submittedHud : DanteHudDisplay{};

    const auto &legacy = g_legacyHud;
    if (!legacy.active || !legacy.hpVisible || !legacy.display.values.visible ||
        now - legacy.hpUpdated >= HUD_STALE || now - legacy.display.updated >= HUD_STALE)
        return {};

    DanteHudDisplay display = legacy.display;
    if (now - legacy.rankUpdated >= HUD_STALE)
        display.values.rank = 0;
    if (now - legacy.weaponUpdated >= HUD_STALE)
        display.values.melee = display.values.gun = UINT32_MAX;
    return display;
}

uint32_t pcsx2gs::DanteHudReady()
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    return g_hudRendererReady ? 1u : 0u;
}

uint32_t pcsx2gs::DanteHudOwnsGeneration(uint32_t generation)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    const auto &submitted = g_submittedHud;
    return g_hudRendererReady && g_snapshotHud && submitted.values.character == 1 &&
        submitted.values.visible && submitted.values.generation == generation &&
        submitted.ownership == g_hudReceiptOwnership && g_hudReceiptAt != HudClock::time_point{} &&
        HudClock::now() - g_hudReceiptAt < HUD_RECEIPT_STALE;
}

void pcsx2gs::ClearDanteHudState()
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    g_legacyHud = {};
    g_snapshotHud = false;
    g_submittedHud = {};
    g_samanosukeEquipment = {};
    g_samanosukeEquipmentUpdated = {};
    g_hudField = {};
    g_hudSecondaryTail = {};
    g_presentHud = {};
    g_hudPresentInProgress = false;
    g_hudOsdRendered = false;
    g_hudReceiptOwnership = 0;
    g_hudReceiptAt = {};
    UpdateDanteHudFastFlag();
}

void pcsx2gs::SetDanteHudSnapshot(const DodDanteHudSnapshot *snapshot)
{
    if (!snapshot || snapshot->version != 1 || snapshot->size < sizeof(DodDanteHudSnapshot))
        return;

    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    g_snapshotHud = true;
    const auto now = HudClock::now();
    auto &submitted = g_submittedHud;
    if (submitted.values.character == 2 && snapshot->character != 1)
        return;
    if (snapshot->character != 1 || !snapshot->visible || !snapshot->hpMax)
    {
        g_legacyHud = {};
        submitted = {};
        g_hudSecondaryTail = {};
        if (!g_hudPresentInProgress)
            g_presentHud = {};
    }
    else
    {
        const auto previous = submitted.values;
        const bool newOwner = !previous.visible || previous.character != 1 ||
            previous.generation != snapshot->generation ||
            now - submitted.updated >= HUD_STALE;
        if (newOwner)
        {
            submitted.ownership = ++g_nextHudOwnership;
            g_hudSecondaryTail = {};
        }
        submitted.values = *snapshot;
        submitted.samanosuke = {};
        auto &values = submitted.values;
        values.hp = std::min(values.hp, values.hpMax);
        values.dtUnlocked = values.dtUnlocked && values.dtMax;
        values.dtActive = values.dtUnlocked && values.dtActive;
        values.dt = values.dtUnlocked ? std::min(values.dt, values.dtMax) : 0;
        values.rank = values.rank <= 7 ? values.rank : 0;
        values.rankFill = std::min(values.rankFill, 1000u);
        values.melee = values.melee <= 1 ? values.melee : UINT32_MAX;
        values.gun = values.gun <= 1 ? values.gun : UINT32_MAX;
        if (newOwner || values.melee != previous.melee)
            submitted.meleeChanged = now;
        if (newOwner || values.gun != previous.gun)
            submitted.gunChanged = now;
        submitted.updated = now;
    }
    UpdateDanteHudFastFlag();
}

void pcsx2gs::SetSamanosukeHudSnapshot(const DodSamanosukeHudSnapshot *snapshot)
{
    if (!snapshot || snapshot->version != 1 || snapshot->size < sizeof(DodSamanosukeHudSnapshot))
        return;

    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    auto &submitted = g_submittedHud;
    if (!snapshot->visible || !snapshot->hpMax)
    {
        if (submitted.values.character != 2)
            return;
        submitted = {};
        g_hudSecondaryTail = {};
        if (!g_hudPresentInProgress)
            g_presentHud = {};
    }
    else
    {
        g_snapshotHud = true;
        const auto now = HudClock::now();
        const auto &previous = submitted.values;
        if (!previous.visible || previous.character != 2 || previous.generation != snapshot->generation ||
            now - submitted.updated >= HUD_STALE)
        {
            submitted.ownership = ++g_nextHudOwnership;
            g_hudSecondaryTail = {};
        }
        submitted.values = {};
        submitted.values.character = 2;
        submitted.values.generation = snapshot->generation;
        submitted.values.visible = 1;
        submitted.values.hp = std::min(snapshot->hp, snapshot->hpMax);
        submitted.values.hpMax = snapshot->hpMax;
        submitted.samanosuke = *snapshot;
        submitted.updated = now;
    }
    UpdateDanteHudFastFlag();
}

uint32_t pcsx2gs::SamanosukeHudOwnsGeneration(uint32_t generation)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    const auto &submitted = g_submittedHud;
    return g_hudRendererReady && g_snapshotHud && submitted.values.character == 2 &&
        submitted.values.visible && submitted.values.generation == generation &&
        submitted.ownership == g_hudReceiptOwnership && g_hudReceiptAt != HudClock::time_point{} &&
        HudClock::now() - g_hudReceiptAt < HUD_RECEIPT_STALE;
}

void pcsx2gs::SetSamanosukeWeapon(uint32_t weapon, uint32_t serial)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (serial == g_samanosukeWeaponSerial)
        return;
    g_samanosukeWeaponSerial = serial;
    g_samanosukeWeapon = weapon;
    g_samanosukeWeaponChanged = HudClock::now();
}

void pcsx2gs::SetSamanosukeEquipmentSnapshot(const DodSamanosukeEquipmentSnapshot *snapshot)
{
    if (!snapshot || snapshot->version != 1 || snapshot->size < sizeof(DodSamanosukeEquipmentSnapshot))
        return;
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    const bool visible = snapshot->visible && dod_samanosuke_ui::validEquipmentBounds(*snapshot);
    g_samanosukeEquipment = visible ? *snapshot : DodSamanosukeEquipmentSnapshot{};
    g_samanosukeEquipmentUpdated = visible ? HudClock::now() : HudClock::time_point{};
}

void pcsx2gs::SetDanteActive(uint32_t active)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (g_snapshotHud)
        return;
    if (!active)
    {
        g_legacyHud = {};
        g_hudSecondaryTail = {};
        if (!g_hudPresentInProgress)
            g_presentHud = {};
    }
    g_legacyHud.active = active != 0;
    UpdateDanteHudFastFlag();
}

void pcsx2gs::SetDanteHud(uint32_t visible, uint32_t, uint32_t maximum)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (g_snapshotHud)
        return;
    g_legacyHud.hpVisible = g_legacyHud.active && visible && maximum;
    g_legacyHud.hpUpdated = HudClock::now();
    UpdateDanteHudFastFlag();
}

void pcsx2gs::SetDanteGauge(uint32_t visible, uint32_t hp, uint32_t hpmax, uint32_t dt, uint32_t dtmax)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (g_snapshotHud)
        return;
    auto &display = g_legacyHud.display;
    auto &values = display.values;
    values.character = 1;
    values.visible = g_legacyHud.active && visible && hpmax;
    values.hp = hp;
    values.hpMax = hpmax;
    values.dt = dt;
    values.dtMax = dtmax;
    values.dtUnlocked = dtmax != 0;
    display.updated = HudClock::now();
    UpdateDanteHudFastFlag();
}

void pcsx2gs::SetDanteWeapon(uint32_t melee, uint32_t gun, uint32_t changeMask)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (g_snapshotHud || !g_legacyHud.active)
        return;
    auto &display = g_legacyHud.display;
    const bool first = g_legacyHud.weaponUpdated == HudClock::time_point{};
    const auto now = HudClock::now();
    display.values.melee = melee <= 1 ? melee : UINT32_MAX;
    display.values.gun = gun <= 1 ? gun : UINT32_MAX;
    if (first || (changeMask & 1u))
        display.meleeChanged = now;
    if (first || (changeMask & 2u))
        display.gunChanged = now;
    g_legacyHud.weaponUpdated = now;
}

void pcsx2gs::SetDanteRank(uint32_t visible, uint32_t level, uint32_t fill)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (g_snapshotHud)
        return;
    auto &values = g_legacyHud.display.values;
    values.rank = g_legacyHud.active && visible && level <= 7 ? level : 0;
    values.rankFill = std::min(fill, 1000u);
    g_legacyHud.rankUpdated = HudClock::now();
}

static bool LatchDanteHudField()
{
    if (!g_hudField.latched)
    {
        g_hudField.latched = true;
        if (g_hudRendererReady)
            g_hudField.display = PendingDanteHud(HudClock::now());
    }
    return g_hudField.display.values.visible != 0;
}

bool pcsx2gs::ObserveDanteHudDraw(uint64_t draw, uint32_t view, unsigned stage, uint32_t palette, uint64_t &ownership)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (!LatchDanteHudField())
        return false;

    auto &field = g_hudField;
    if (stage == 1)
    {
        field.borderDraw = draw;
        field.borderView = view;
        field.borderPalette = palette;
        field.fillDraw = 0;
        field.suppressed = true;
        ownership = field.display.ownership;
        return true;
    }
    if (stage == 2 && field.borderDraw && field.borderView == view && palette == field.borderPalette + 5u &&
        (draw == field.borderDraw + 1 || (field.fillDraw == field.borderDraw + 1 && draw == field.borderDraw + 2)))
    {
        field.fillDraw = draw;
        return true;
    }
    return false;
}

bool pcsx2gs::DanteHudExtra(uint64_t draw, uint32_t view, unsigned kind)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (!LatchDanteHudField())
        return false;

    auto &field = g_hudField;
    if (kind == 5)
    {
        field.markerDraw = draw;
        field.markerHidden = false;
        field.markerUsedTail = false;
    }
    if (kind == 1)
    {
        field.emblemDraw = draw;
        field.emblemView = view;
        field.suppressed = true;
        return true;
    }
    if (kind == 2)
        return field.emblemDraw && field.emblemView == view && draw == field.emblemDraw + 1;
    if (kind == 3)
    {
        const bool afterFill = field.fillDraw && field.borderView == view && draw > field.fillDraw && draw <= field.fillDraw + 3;
        const bool afterEmpty = field.borderDraw && field.borderView == view && !field.display.values.hp &&
            draw > field.borderDraw && draw <= field.borderDraw + 3;
        if (afterFill || afterEmpty)
        {
            field.secondaryDraw = draw;
            field.secondaryLastDraw = draw;
            field.secondaryView = view;
            return true;
        }
    }
    if ((kind == 4 || kind == 5) && field.secondaryDraw && field.secondaryView == view &&
        draw > field.secondaryDraw && draw <= field.secondaryDraw + 2)
    {
        field.secondaryLastDraw = kind == 4 ? draw : 0;
        if (kind == 5)
            field.markerHidden = true;
        return true;
    }
    if (kind == 5 && g_hudSecondaryTail.nextDraw == draw && g_hudSecondaryTail.view == view &&
        g_hudSecondaryTail.ownership == field.display.ownership)
    {
        g_hudSecondaryTail = {};
        field.markerHidden = true;
        field.markerUsedTail = true;
        return true;
    }
    return false;
}

static bool DanteHudOwnsPresentedField()
{
    const auto pending = PendingDanteHud(HudClock::now());
    return pending.values.visible && pending.values.character == g_presentHud.values.character &&
        pending.values.generation == g_presentHud.values.generation && pending.ownership == g_presentHud.ownership;
}

static void TraceDanteHudPresent(const std::array<pcsx2gs::DanteHudSurface, 2> &outputs,
    const DanteHudDisplay &pending, bool idle, uint64_t draws, uint64_t transfers, const char *reason)
{
    struct TraceWindow
    {
        unsigned long long start = 0;
        unsigned remaining = 0;
        bool waitForDante = false;
    };
    static TraceWindow trace = [] {
        TraceWindow result;
        if (const char *setting = std::getenv("DOD_R28_HUD_TRACE"))
        {
            if (std::strcmp(setting, "1") == 0)
                return TraceWindow{0, 360, true};
            char extra;
            if (std::sscanf(setting, "%llu:%u%c", &result.start, &result.remaining, &extra) == 2)
                result.remaining = std::min(result.remaining, 1800u);
            else
                result = {};
        }
        return result;
    }();
    if (!trace.remaining || g_dodGsField < trace.start)
        return;
    if (trace.waitForDante && !pending.values.visible && !outputs[0].ownership && !outputs[1].ownership)
        return;
    trace.waitForDante = false;
    --trace.remaining;
    std::fprintf(stderr, "[r28-hud] field=%llu draw=%llu tx=%llu idle=%u ready=%u visible=%u gen=%u owner=%llu "
        "border=%llu written_view=%x fill=%llu fb0=%x view0=%x own0=%llu mark0=%llu fb1=%x view1=%x own1=%llu mark1=%llu "
        "show=%u reason=%s marker=%llu marker_hidden=%u marker_tail=%u tail_next=%llu\n",
        g_dodGsField, static_cast<unsigned long long>(draws), static_cast<unsigned long long>(transfers),
        unsigned(idle), unsigned(g_hudRendererReady), pending.values.visible, pending.values.generation,
        static_cast<unsigned long long>(pending.ownership),
        static_cast<unsigned long long>(g_hudField.borderDraw), g_hudField.borderView,
        static_cast<unsigned long long>(g_hudField.fillDraw),
        outputs[0].view & 0x3fffu, outputs[0].view, static_cast<unsigned long long>(outputs[0].ownership),
        static_cast<unsigned long long>(outputs[0].borderDraw),
        outputs[1].view & 0x3fffu, outputs[1].view, static_cast<unsigned long long>(outputs[1].ownership),
        static_cast<unsigned long long>(outputs[1].borderDraw), g_presentHud.values.visible, reason,
        static_cast<unsigned long long>(g_hudField.markerDraw), unsigned(g_hudField.markerHidden),
        unsigned(g_hudField.markerUsedTail), static_cast<unsigned long long>(g_hudSecondaryTail.nextDraw));
}

void pcsx2gs::BeginDanteHudPresent(const std::array<DanteHudSurface, 2> &outputs, bool idle,
    uint64_t drawsBeforeMerge, uint64_t draws, uint64_t transfers)
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    g_hudPresentInProgress = true;
    g_hudOsdRendered = false;
    const auto pending = PendingDanteHud(HudClock::now());
    // Merge increments the draw counter without consuming a guest draw. Keep
    // the exact next guest draw eligible across any intervening idle merges.
    const auto &field = g_hudField;
    if (pending.values.visible && field.secondaryLastDraw && field.secondaryLastDraw == drawsBeforeMerge &&
        field.display.ownership == pending.ownership)
    {
        g_hudSecondaryTail = {draws + 1, field.display.ownership, field.secondaryView};
    }
    else if (pending.values.visible && idle && g_hudSecondaryTail.nextDraw == drawsBeforeMerge + 1 &&
        g_hudSecondaryTail.ownership == pending.ownership)
    {
        g_hudSecondaryTail.nextDraw = draws + 1;
    }
    else
    {
        g_hudSecondaryTail = {};
    }
    const char *reason = "legacy";
    if (g_snapshotHud)
    {
        const auto owned = std::find_if(outputs.begin(), outputs.end(), [&](const auto &output) {
            return g_hudRendererReady && pending.values.visible && output.ownership && output.ownership == pending.ownership;
        });
        if (owned != outputs.end())
        {
            // Keep native suppression tied to the content being scanned out.
            // One field can draw the back buffer while presenting the front buffer.
            const auto &latched = g_hudField.display;
            g_presentHud = latched.ownership == pending.ownership ? latched : pending;
            reason = owned->borderDraw == g_hudField.borderDraw ? "matched-output" : "retained-output";
        }
        else
        {
            g_presentHud = {};
            reason = !pending.values.visible ? "hidden" :
                !g_hudRendererReady ? "renderer-unavailable" : "unowned-output";
        }
    }
    else if (g_hudField.suppressed)
    {
        g_presentHud = g_hudField.display;
    }
    else if (!idle || !DanteHudOwnsPresentedField())
    {
        g_presentHud = {};
    }
    TraceDanteHudPresent(outputs, pending, idle, draws, transfers, reason);
}

void pcsx2gs::EndDanteHudPresent()
{
    std::lock_guard<std::mutex> lock(g_danteHudMutex);
    if (g_snapshotHud && g_hudOsdRendered)
    {
        // Refresh the receipt only after a stamped output was actually composited.
        if (g_presentHud.values.visible && DanteHudOwnsPresentedField())
        {
            g_hudReceiptOwnership = g_presentHud.ownership;
            g_hudReceiptAt = HudClock::now();
        }
        else
        {
            g_hudReceiptAt = {};
        }
    }
    g_hudPresentInProgress = false;
    g_hudField = {};
    if (g_presentHud.values.visible && !DanteHudOwnsPresentedField())
        g_presentHud = {};
    UpdateDanteHudFastFlag();
}

static void DrawDanteHud(const DanteHudDisplay &hud, ImVec2 display)
{
    const auto &values = hud.values;
    if (!values.visible)
        return;

    // The original tutorials start at the middle of the 4:3 play area. Keep
    // this group within its left half, including when the host letterboxes.
    const float scale = std::min(display.x / 512.0f, display.y / 384.0f);
    const float left = (display.x - 512.0f * scale) * .5f + 18.0f * scale;
    const float top = (display.y - 384.0f * scale) * .5f + 17.0f * scale;
    ImDrawList *list = ImGui::GetForegroundDrawList();
    auto point = [&](float x, float y) { return ImVec2(left + x * scale, top + y * scale); };
    auto artwork = [&](const auto *runs, size_t count, float x, float y, float sx, float sy,
                       float first, float last, float opacity = 1.0f, bool green = false) {
        for (size_t i = 0; i < count; ++i)
        {
            const auto &r = runs[i];
            const float l = std::max(first, float(r.x));
            const float h = std::min(last, float(r.x + r.w));
            if (l >= h)
                continue;
            const unsigned alpha = unsigned(float(r.color >> 24) * opacity);
            unsigned color = r.color & 0x00ffffffu;
            if (green)
            {
                const unsigned v = (color & 255u) * 3u / 4u + 52u;
                color = (v * 5u / 8u) | (v << 8) | ((v / 3u) << 16);
            }
            list->AddRectFilled(point(x + (l - first) * sx, y + r.y * sy),
                point(x + (h - first) * sx, y + (r.y + 1) * sy), color | (alpha << 24));
        }
    };
    auto fraction = [](uint32_t value, uint32_t maximum) {
        return maximum ? float(std::min(value, maximum)) / float(maximum) : 0.0f;
    };

    constexpr float healthW = 214.0f, healthH = 19.0f;
    artwork(dante_gauge_art::model4, std::size(dante_gauge_art::model4), 0, 0,
        healthW / dante_gauge_art::width4, healthH / dante_gauge_art::height4, 0, dante_gauge_art::width4);
    list->AddRectFilled(point(18, 6), point(201, 12.5f), IM_COL32(15, 17, 15, 215));
    artwork(dante_gauge_art::model5, std::size(dante_gauge_art::model5), 18, 6,
        183.0f / dante_gauge_art::width5, 6.5f / dante_gauge_art::height5, 0,
        dante_gauge_art::width5 * fraction(values.hp, values.hpMax), 1, true);

    if (values.dtUnlocked && values.dtMax)
    {
        // A continuous rail represents native capacity. One donor jewel is a
        // fixed ornament and has no resource value.
        constexpr float start = 20, end = 152, y = 26;
        const float fill = (end - start) * fraction(values.dt, values.dtMax);
        list->AddRectFilled(point(start, y - 1), point(end, y + 7), IM_COL32(16, 14, 14, 224), scale * 2);
        list->AddRect(point(start, y - 1), point(end, y + 7), IM_COL32(114, 100, 78, 230), scale * 2);
        if (fill > 0)
        {
            list->AddRectFilledMultiColor(point(start + 1, y), point(start + 1 + fill * (end - start - 2) / (end - start), y + 6),
                values.dtActive ? IM_COL32(252, 171, 105, 255) : IM_COL32(218, 171, 80, 255),
                values.dtActive ? IM_COL32(255, 217, 143, 255) : IM_COL32(242, 210, 119, 255),
                IM_COL32(161, 72, 35, 255), IM_COL32(121, 78, 31, 255));
        }
        artwork(dante_gauge_art::model6, std::size(dante_gauge_art::model6), 3, 19, .64f, .64f, 88, 108);
    }

    const auto now = HudClock::now();
    auto weapon = [&](uint32_t slot, const auto &sprites, HudClock::time_point changed, float center) {
        if (slot > 1 || changed == HudClock::time_point{})
            return;
        const float age = std::chrono::duration<float>(now - changed).count();
        const float opacity = std::clamp((1.2f - age) / .24f, 0.0f, 1.0f);
        if (opacity == 0)
            return;

        const auto &sprite = sprites[slot];
        const float s = 22.0f / std::max(sprite.width, sprite.height);
        const unsigned alpha = unsigned(opacity * 205.0f);
        list->AddRectFilled(point(center - 14, 19), point(center + 14, 43),
            IM_COL32(19, 16, 17, alpha), 3.0f * scale);
        list->AddRect(point(center - 14, 19), point(center + 14, 43),
            IM_COL32(112, 91, 70, alpha), 3.0f * scale);
        artwork(sprite.runs, sprite.count, center - sprite.width * s * .5f, 31.0f - sprite.height * s * .5f,
            s, s, 0, float(sprite.width), opacity);
    };
    weapon(values.melee, dante_weapon_art::melee, hud.meleeChanged, 174);
    weapon(values.gun, dante_weapon_art::gun, hud.gunChanged, 205);

    if (values.rank)
    {
        const auto &sprite = dante_rank_art::sprites[values.rank - 1];
        const float y = values.dtUnlocked ? 39.0f : 23.0f;
        constexpr float s = .42f;
        artwork(sprite.runs, sprite.count, 4, y, s, s, 0, float(sprite.width));
        const float rankX = 11.0f + sprite.width * s;
        const float rankY = y + 10.0f;
        artwork(dante_rank_art::sword, std::size(dante_rank_art::sword), rankX, rankY - 6, .45f, .45f, 0, 111);
        const float fill = fraction(values.rankFill, 1000);
        if (fill > 0)
            list->AddRectFilled(point(rankX + 11.25f, rankY + 3), point(rankX + 11.25f + 14.4f * fill, rankY + 4.5f),
                IM_COL32(218, 62, 43, 255));
    }
}

void ImGuiManager::RenderOSD()
{
    if (ImGui::GetCurrentContext() && g_gs_device && g_gs_device->GetRenderAPI() == RenderAPI::D3D11)
    {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        if (display.x > 0 && display.y > 0)
        {
            DanteHudDisplay hud;
            DodSamanosukeEquipmentSnapshot equipment;
            uint32_t samWeapon = UINT32_MAX;
            float samWeaponAge = -1;
            {
                std::lock_guard<std::mutex> lock(g_danteHudMutex);
                g_hudOsdRendered = g_hudPresentInProgress;
                if (!g_hudPresentInProgress && g_presentHud.values.visible && !DanteHudOwnsPresentedField())
                    g_presentHud = {};
                hud = g_presentHud;
                if (g_samanosukeEquipment.visible && HudClock::now() - g_samanosukeEquipmentUpdated < HUD_STALE)
                    equipment = g_samanosukeEquipment;
                if (g_samanosukeWeaponChanged != HudClock::time_point{})
                {
                    samWeapon = g_samanosukeWeapon;
                    samWeaponAge = std::chrono::duration<float>(HudClock::now() - g_samanosukeWeaponChanged).count();
                }
            }
            if (hud.values.character == 2)
            {
                dod_samanosuke_ui::renderHud(hud.samanosuke, display);
                if (hud.samanosuke.visible)
                    dod_samanosuke_ui::renderWeapon(samWeapon, samWeaponAge, display);
            }
            else
                DrawDanteHud(hud, display);
            dod_samanosuke_ui::renderEquipment(equipment, display, g_osdFont ? g_osdFont : ImGui::GetFont());
        }
    }
    Pcsx2GsMenuFn menu;
    void *menuUser;
    {
        std::lock_guard<std::mutex> lock(g_menuMutex);
        menu = g_menuDraw;
        menuUser = g_menuUser;
    }
    if (menu)
        menu(&g_ui, menuUser);

    std::string top, bottom;
    uint32_t topRgba;
    float topAlpha;
    {
        std::lock_guard<std::mutex> lock(g_osdMutex);
        top = g_osdTop;
        bottom = g_osdBottom;
        topRgba = g_osdTopRgba;
        topAlpha = g_osdTopAlpha;
    }
    if ((top.empty() || topAlpha <= 0.0f) && bottom.empty())
        return;
    ImDrawList *list = ImGui::GetForegroundDrawList();
    ImFont *font = g_osdFont ? g_osdFont : ImGui::GetFont();
    const float height = ImGui::GetIO().DisplaySize.y;
    const float size = std::max(16.0f, std::floor(height / 36.0f));
    const auto box = [&](const std::string &text, float x, float y, ImU32 background, ImU32 foreground)
    {
        const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str());
        list->AddRectFilled(ImVec2(x - 8.0f, y - 6.0f), ImVec2(x + extent.x + 8.0f, y + extent.y + 6.0f), background);
        list->AddText(font, size, ImVec2(x, y), foreground, text.c_str());
    };
    if (!top.empty() && topAlpha > 0.0f)
    {
        const auto channel = [&](int shift) { return static_cast<int>((topRgba >> shift) & 0xFFu); };
        const int alpha = static_cast<int>(channel(24) * topAlpha);
        box(top, 24.0f, 20.0f, IM_COL32(channel(0), channel(8), channel(16), alpha),
            IM_COL32(255, 255, 255, static_cast<int>(255 * topAlpha)));
    }
    if (!bottom.empty())
        box(bottom, 16.0f, height - size - 20.0f, IM_COL32(0, 0, 0, 153), IM_COL32(255, 255, 255, 255));
}

void FullscreenUI::Render()
{
}

const ImFontLoader *ImGuiFreeType::GetFontLoader()
{
    return nullptr;
}

// --- GS dumps, video capture, PNG snapshots (left out) ---
std::unique_ptr<GSDumpBase> GSDumpBase::CreateUncompressedDump(const std::string &fn, const std::string &serial, u32 crc, u32 screenshot_width,
                                                               u32 screenshot_height, const u32 *screenshot_pixels, const freezeData &fd,
                                                               const GSPrivRegSet *regs)
{
    return nullptr;
}

std::unique_ptr<GSDumpBase> GSDumpBase::CreateXzDump(const std::string &fn, const std::string &serial, u32 crc, u32 screenshot_width,
                                                     u32 screenshot_height, const u32 *screenshot_pixels, const freezeData &fd,
                                                     const GSPrivRegSet *regs)
{
    return nullptr;
}

std::unique_ptr<GSDumpBase> GSDumpBase::CreateZstDump(const std::string &fn, const std::string &serial, u32 crc, u32 screenshot_width,
                                                      u32 screenshot_height, const u32 *screenshot_pixels, const freezeData &fd,
                                                      const GSPrivRegSet *regs)
{
    return nullptr;
}

void GSDumpBase::ReadFIFO(u32 size)
{
}

void GSDumpBase::Transfer(int index, const u8 *mem, size_t size)
{
}

bool GSDumpBase::VSync(int field, bool last, const GSPrivRegSet *regs)
{
    return false;
}

bool GSCapture::BeginCapture(float fps, GSVector2i recommendedResolution, float aspect, std::string filename)
{
    return false;
}

bool GSCapture::DeliverVideoFrame(GSTexture *stex)
{
    return false;
}

void GSCapture::EndCapture()
{
}

bool GSCapture::IsCapturing()
{
    return false;
}

bool GSCapture::IsCapturingVideo()
{
    return false;
}

GSVector2i GSCapture::GetSize()
{
    return GSVector2i(0, 0);
}

std::string GSCapture::GetNextCaptureFileName()
{
    return {};
}

void GSCapture::Flush()
{
}

// [DoD] PCSX2's draw dumps (Bridge.cpp dump_dir) save through here: a 32-bit BMP (BGRA, the alpha kept in the
// fourth byte) beside the requested name, whatever its extension; R8I one channel as grey. g_dodDumpPng (the F8
// capture, Bridge.cpp): a PNG instead (WIC), opaque unless the format keeps the alpha, about a quarter of the size.
bool g_dodDumpPng = false;

bool GSPng::Save(GSPng::Format fmt, const std::string &file, const u8 *image, int w, int h, int pitch, int compression, bool rb_swapped)
{
    if (!image || w <= 0 || h <= 0)
        return false;
    std::string name = file;
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && name.find_first_of("/\\", dot) == std::string::npos)
        name.resize(dot);
    if (g_dodDumpPng)
    {
        std::vector<u8> rgba(static_cast<size_t>(w) * 4u * static_cast<size_t>(h));
        for (int y = 0; y < h; ++y)
        {
            const u8 *src = image + static_cast<size_t>(y) * static_cast<size_t>(pitch);
            u8 *d = &rgba[static_cast<size_t>(y) * static_cast<size_t>(w) * 4u];
            for (int x = 0; x < w; ++x, d += 4)
            {
                if (fmt == R8I_PNG)
                {
                    d[0] = d[1] = d[2] = src[x];
                    d[3] = 255;
                    continue;
                }
                const u8 *s = src + static_cast<size_t>(x) * 4u;
                d[0] = rb_swapped ? s[2] : s[0];
                d[1] = s[1];
                d[2] = rb_swapped ? s[0] : s[2];
                d[3] = fmt == RGBA_PNG ? s[3] : 255;
            }
        }
        return GSTextureReplacements::SavePNGImage(name + ".png", static_cast<u32>(w), static_cast<u32>(h), rgba.data(),
                                                   static_cast<u32>(w) * 4u);
    }
    name += ".bmp";
    FILE *f = std::fopen(name.c_str(), "wb");
    if (!f)
        return false;
    const u32 rowBytes = static_cast<u32>(w) * 4u;
    const u32 dataBytes = rowBytes * static_cast<u32>(h);
    u8 header[54] = {'B', 'M'};
    const auto put32 = [&](int at, u32 v) { std::memcpy(header + at, &v, 4); };
    put32(2, 54u + dataBytes);
    put32(10, 54u);
    put32(14, 40u);
    put32(18, static_cast<u32>(w));
    put32(22, static_cast<u32>(-h)); // top-down
    header[26] = 1;
    header[28] = 32;
    put32(34, dataBytes);
    std::fwrite(header, 1, sizeof(header), f);
    std::vector<u8> row(rowBytes);
    for (int y = 0; y < h; ++y)
    {
        const u8 *src = image + static_cast<size_t>(y) * static_cast<size_t>(pitch);
        for (int x = 0; x < w; ++x)
        {
            u8 *d = &row[static_cast<size_t>(x) * 4u];
            if (fmt == R8I_PNG)
            {
                d[0] = d[1] = d[2] = src[x];
                d[3] = 255;
                continue;
            }
            const u8 *s = src + static_cast<size_t>(x) * 4u;
            d[0] = rb_swapped ? s[0] : s[2];
            d[1] = s[1];
            d[2] = rb_swapped ? s[2] : s[0];
            d[3] = s[3];
        }
        std::fwrite(row.data(), 1, rowBytes, f);
    }
    std::fclose(f);
    return true;
}

RGBA8Image::RGBA8Image() = default;

RGBA8Image::RGBA8Image(RGBA8Image &&move)
    : Image(move)
{
}

bool RGBA8Image::SaveToFile(const char *filename, u8 quality) const
{
    return false;
}

// [DoD] GSTextureReplacements' loader threads run below normal priority: three of them decoding HD textures must not
// take CPU time from the game's EE / GS / IOP threads.
void pcsx2gsDodLowerThreadPriority()
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
}





