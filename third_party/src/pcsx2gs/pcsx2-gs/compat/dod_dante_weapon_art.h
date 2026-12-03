// Data-free stand-in written by stub_art.py: the original artwork is not part of the public port.
#pragma once
#include <cstdint>
namespace dante_weapon_art {
struct Run { uint16_t x,y,w; uint32_t color; };
inline constexpr Run rebellion[1] = {};
inline constexpr Run cerberus[1] = {};
inline constexpr Run shotgun[1] = {};
inline constexpr Run ebony_ivory[1] = {};
struct Sprite {const Run *runs; unsigned count; float x,y; unsigned width,height;};
inline constexpr Sprite s_rebellion={rebellion,1,152.8797150f,-91.4990692f,101,101};
inline constexpr Sprite s_cerberus={cerberus,1,168.5805206f,-107.6063004f,70,69};
inline constexpr Sprite s_shotgun={shotgun,1,-241.4173889f,-113.7822723f,77,56};
inline constexpr Sprite s_ebony_ivory={ebony_ivory,1,-238.8045807f,-113.7822723f,72,56};
inline constexpr Sprite melee[]={s_rebellion,s_cerberus};
inline constexpr Sprite gun[]={s_shotgun,s_ebony_ivory};
}
