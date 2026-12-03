#pragma once
#include <array>
#include <atomic>
#include <cstdint>

namespace pcsx2gs
{
extern std::atomic<bool> DanteHudFastEnabled;

// Identify one logical VRAM view within its actual render target. A
// double-buffered target may contain both views in the same backing texture.
struct DanteHudSurface
{
    uint64_t ownership = 0;
    uint64_t borderDraw = 0;
    uint32_t view = UINT32_MAX;
};

constexpr uint32_t DanteHudView(uint32_t block, uint32_t width, uint32_t format)
{
    return block | (width << 14) | (format << 20);
}

// GS thread only. Native suppression and the overlay share one snapshot per field.
bool ObserveDanteHudDraw(uint64_t draw, uint32_t view, unsigned stage, uint32_t palette, uint64_t &ownership);
bool DanteHudExtra(uint64_t draw, uint32_t view, unsigned kind);
void BeginDanteHudPresent(const std::array<DanteHudSurface, 2> &outputs, bool idle,
    uint64_t drawsBeforeMerge, uint64_t draws, uint64_t transfers);
void EndDanteHudPresent();
}
