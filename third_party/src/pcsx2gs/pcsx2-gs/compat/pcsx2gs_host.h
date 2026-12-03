// What the port tells PCSX2's GS about its host (docs/GS_PCSX2.md). Implemented in HostStubs.cpp.
#pragma once

#include "common/WindowInfo.h"
#include "pcsx2gs_api.h"
#include "dod_dante_hud_snapshot.h"
#include "dod_samanosuke_hud_snapshot.h"

#include <cstdint>
#include <string>

namespace pcsx2gs
{
    // The window the GS renders into (Host::AcquireRenderWindow returns it).
    void SetRenderWindow(const WindowInfo &window);
    // Folders: resources = the folder holding PCSX2's "shaders/" (dx11, dx12...); cache = shader cache.
    void SetFolders(const std::string &resources, const std::string &cache);
    // Replacement textures: the folder holding "replacements/" (any name; it stands for the serial folder).
    void SetTextureFolder(const std::string &folder);
    // Field rate the GS paces for (GetVerticalFrequency), e.g. 59.94.
    void SetVerticalFrequency(double hz);
    // Texts ImGuiManager::RenderOSD draws (pcsx2gs_api.h set_osd); thread-safe.
    void SetOsd(const char *top, uint32_t topRgba, float topAlpha, const char *bottom);
    // Thread-safe HUD publication. A snapshot takes precedence over the legacy inputs.
    void SetDanteHudSnapshot(const DodDanteHudSnapshot *snapshot);
    void SetSamanosukeHudSnapshot(const DodSamanosukeHudSnapshot *snapshot);
    uint32_t SamanosukeHudOwnsGeneration(uint32_t generation);
    void SetSamanosukeEquipmentSnapshot(const DodSamanosukeEquipmentSnapshot *snapshot);
    // Samanosuke weapon switch HUD (2026-11-12): weapon 0 Kuga, 1 Tensou, 2 true sword; a new serial
    // marks a change.
    void SetSamanosukeWeapon(uint32_t weapon, uint32_t serial);
    uint32_t DanteHudOwnsGeneration(uint32_t generation);
    uint32_t DanteHudReady();
    void ClearDanteHudState();
    void SetDanteActive(uint32_t active);
    void SetDanteHud(uint32_t visible, uint32_t hp, uint32_t maximum);
    void SetDanteGauge(uint32_t visible, uint32_t hp, uint32_t hpmax, uint32_t dt, uint32_t dtmax);
    void SetDanteWeapon(uint32_t melee, uint32_t gun, uint32_t changeMask);
    void SetDanteRank(uint32_t visible, uint32_t level, uint32_t fill);
    // In-game menu (pcsx2gs_api.h set_menu / menu_input); thread-safe.
    void SetMenu(Pcsx2GsMenuFn draw, void *user);
    void MenuInput(const Pcsx2GsMenuInput *input);
}
