// Data-free stand-in written by stub_art.py: the original artwork is not part of the public port.
#pragma once
#include <cstdint>
namespace dante_rank_art {
struct Run { uint16_t x,y,w; uint32_t color; };
inline constexpr Run rank1[1] = {};
inline constexpr Run rank2[1] = {};
inline constexpr Run rank3[1] = {};
inline constexpr Run rank4[1] = {};
inline constexpr Run rank5[1] = {};
inline constexpr Run rank6[1] = {};
inline constexpr Run rank7[1] = {};
inline constexpr Run sword[1] = {};
struct Sprite { const Run *runs; unsigned count, width, height; };
inline constexpr Sprite sprites[] = {
{rank1, sizeof(rank1)/sizeof(Run), 120, 46},
{rank2, sizeof(rank2)/sizeof(Run), 129, 47},
{rank3, sizeof(rank3)/sizeof(Run), 126, 48},
{rank4, sizeof(rank4)/sizeof(Run), 132, 48},
{rank5, sizeof(rank5)/sizeof(Run), 121, 46},
{rank6, sizeof(rank6)/sizeof(Run), 208, 46},
{rank7, sizeof(rank7)/sizeof(Run), 216, 46},
};
}
