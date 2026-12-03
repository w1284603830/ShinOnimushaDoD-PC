// Data-free stand-in written by stub_art.py: the original artwork is not part of the public port.
#pragma once

#include <cstdint>

namespace dod_samanosuke_art {
struct Run { uint16_t x, y, width; uint32_t color; };
struct Sprite { float x0, y0, x1, y1, u0, v0, u1, v1; unsigned palette; uint32_t tint; };
inline constexpr uint8_t indices[16384] = {};
inline constexpr uint32_t clut[10][16] = {};
inline constexpr Sprite source_sprites[18] = {};
inline constexpr unsigned kuga_label_width = 60, kuga_label_height = 20;
inline constexpr Run kuga_label[1] = {};
inline constexpr unsigned sam_label_width = 60, sam_label_height = 20;
inline constexpr Run sam_label[1] = {};
inline constexpr unsigned kuga_icon0_width = 90, kuga_icon0_height = 45;
inline constexpr Run kuga_icon0[1] = {};
inline constexpr unsigned kuga_icon1_width = 90, kuga_icon1_height = 45;
inline constexpr Run kuga_icon1[1] = {};
inline constexpr unsigned kuga_icon2_width = 90, kuga_icon2_height = 45;
inline constexpr Run kuga_icon2[1] = {};
inline constexpr unsigned kuga_icon3_width = 90, kuga_icon3_height = 45;
inline constexpr Run kuga_icon3[1] = {};
inline constexpr unsigned tensou_label_width = 60, tensou_label_height = 20;
inline constexpr Run tensou_label[1] = {};
inline constexpr unsigned tensou_icon0_width = 90, tensou_icon0_height = 45;
inline constexpr Run tensou_icon0[1] = {};
inline constexpr unsigned true_icon0_width = 90, true_icon0_height = 45;
inline constexpr Run true_icon0[1] = {};
}
