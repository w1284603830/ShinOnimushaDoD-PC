#pragma once

#include "dod_samanosuke_hud_snapshot.h"
#include "dod_samanosuke_ui_art.h"
#include "imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>

namespace dod_samanosuke_ui
{
using dod_samanosuke_art::Sprite;
using dod_samanosuke_art::source_sprites;

struct Draw
{
    ImDrawList *list;
    ImVec2 origin;
    ImVec2 scale;

    ImVec2 point(float x, float y) const { return {origin.x + x * scale.x, origin.y + y * scale.y}; }

    static ImU32 color(unsigned palette, uint32_t tint, int x, int y)
    {
        const unsigned packed = dod_samanosuke_art::indices[y * 128 + x / 2];
        const uint32_t raw = dod_samanosuke_art::clut[palette][(packed >> (4 * (x & 1))) & 15];
        const auto rgb = [&](unsigned shift) {
            return std::min((((raw >> shift) & 255u) * ((tint >> shift) & 255u)) >> 7, 255u);
        };
        const unsigned alpha = std::min(((raw >> 24) * (tint >> 24)) >> 6, 255u);
        return IM_COL32(rgb(0), rgb(8), rgb(16), alpha);
    }

    void sprite(Sprite s) const
    {
        if (s.x1 <= s.x0 || s.y1 <= s.y0 || s.u1 < s.u0 || s.v1 < s.v0 || s.u0 < 0 || s.v0 < 0 ||
            s.u1 > 256 || s.v1 > 128 || s.palette >= 10)
            return;
        const int ul = std::min(255, int(s.u0));
        const int ur = std::max(ul + 1, int(std::ceil(s.u1)));
        const int vt = std::min(127, int(s.v0));
        const int vb = std::max(vt + 1, int(std::ceil(s.v1)));
        const auto edge = [](int pixel, float lo, float hi, float start, float end, int last) {
            if (hi == lo)
                return pixel == last ? end : start;
            return start + (end - start) * std::clamp((pixel - lo) / (hi - lo), 0.0f, 1.0f);
        };
        for (int y = vt; y < vb; ++y)
        {
            const float y0 = edge(y, s.v0, s.v1, s.y0, s.y1, vb);
            const float y1 = edge(y + 1, s.v0, s.v1, s.y0, s.y1, vb);
            for (int x = ul; x < ur;)
            {
                const ImU32 fill = color(s.palette, s.tint, x, y);
                int end = x + 1;
                while (end < ur && color(s.palette, s.tint, end, y) == fill)
                    ++end;
                if (fill & IM_COL32_A_MASK)
                {
                    const float x0 = edge(x, s.u0, s.u1, s.x0, s.x1, ur);
                    const float x1 = edge(end, s.u0, s.u1, s.x0, s.x1, ur);
                    list->AddRectFilled(point(x0, y0), point(x1, y1), fill);
                }
                x = end;
            }
        }
    }

    void clipped(Sprite s, float x0, float y0, float x1, float y1) const
    {
        const float left = std::max(x0, s.x0), right = std::min(x1, s.x1);
        const float top = std::max(y0, s.y0), bottom = std::min(y1, s.y1);
        if (left >= right || top >= bottom)
            return;
        const auto map = [](float x, float lo, float hi, float a, float b) {
            return a + (b - a) * (x - lo) / (hi - lo);
        };
        sprite({left, top, right, bottom,
                map(left, s.x0, s.x1, s.u0, s.u1), map(top, s.y0, s.y1, s.v0, s.v1),
                map(right, s.x0, s.x1, s.u0, s.u1), map(bottom, s.y0, s.y1, s.v0, s.v1), s.palette, s.tint});
    }

    void horizontal(Sprite s, float left, float right) const
    {
        s.x0 = left;
        s.x1 = right;
        sprite(s);
    }

    template<size_t N>
    void runs(const dod_samanosuke_art::Run (&image)[N], float x, float y, float factor) const
    {
        for (const auto &r : image)
            list->AddRectFilled(point(x + r.x * factor, y + r.y * factor),
                point(x + (r.x + r.width) * factor, y + (r.y + 1) * factor), r.color);
    }
};

inline void number(const Draw &d, uint32_t value, bool arrows)
{
    const Sprite original = source_sprites[arrows ? 10 : 12];
    const unsigned limit = arrows ? 2u : 5u;
    value = std::min(value, arrows ? 99u : 99999u);
    const float spacing = arrows ? 12.0f : 10.0f;
    for (unsigned i = 0; i < limit; ++i)
    {
        const float u = (value % 10) * 11.0f;
        Sprite s = original;
        s.u0 = u + .5f;
        s.u1 = u + 10.5f;
        d.horizontal(s, s.x0 - i * spacing, s.x1 - i * spacing);
        value /= 10;
        if (!value)
            break;
    }
}

inline void infinity(const Draw &d)
{
    // The source atlas has digits only. Two linked rings in the digit tint
    // occupy the two-digit counter cell (x=source digit sprite, 12 px pitch).
    const Sprite digit = source_sprites[10];
    const float cy = (digit.y0 + digit.y1) * 0.5f, r = (digit.y1 - digit.y0) * 0.30f;
    const float right = digit.x1, left = digit.x0 - 12.0f;
    const float cx = (left + right) * 0.5f, dx = r * 1.05f;
    const ImU32 color = IM_COL32(0xe8, 0xd8, 0xa8, 0xff);
    for (const float x : {cx - dx, cx + dx})
        d.list->AddCircle(d.point(x, cy), r * d.scale.y, color, 16, 1.6f * d.scale.y);
}

inline void renderHud(const DodSamanosukeHudSnapshot &s, ImVec2 display)
{
    if (!s.visible || !s.hpMax || display.x <= 0 || display.y <= 0)
        return;
    Draw d{ImGui::GetForegroundDrawList(), {}, {display.x / 512.0f, display.y / 224.0f}};
    // DoD's native tutorial starts at x=256. Preserve that region even if
    // a late-game maximum would extend the source plate beyond it.
    const auto end = [](uint32_t value) { return 64 + std::min(float(value) / 10.0f, 186.0f); };
    const auto fillEnd = [](uint32_t value, uint32_t max, float end) {
        return max ? 64 + (end - 64) * float(std::min(value, max)) / float(max) : 64;
    };
    const float hpEnd = end(s.hpMax);
    const float spiritEnd = end(s.spiritMax);
    const Sprite plate = source_sprites[1];

    // Keep the portrait and lower soul panel at their source positions. The
    // two extension strips grow independently, as in the original draw.
    d.clipped(plate, 16, 8, 64, 35.5f);
    d.clipped(plate, 64, 8, 192, 16.625f);
    d.clipped(plate, 64, 26, 192, 35.5f);
    d.clipped(plate, 64, 16.625f, hpEnd, 22);
    d.clipped(plate, 64, 22, spiritEnd, 26);
    if (hpEnd > 192)
        d.horizontal(source_sprites[5], 192, hpEnd);
    if (spiritEnd > 192)
        d.horizontal(source_sprites[3], 192, spiritEnd);
    if (hpEnd > std::max(192.0f, spiritEnd))
    {
        Sprite lowerEdge = source_sprites[7];
        lowerEdge.v1 = lowerEdge.v0;
        d.horizontal(lowerEdge, std::max(192.0f, spiritEnd), hpEnd);
    }
    d.horizontal(source_sprites[4], hpEnd, hpEnd + 5);
    if (hpEnd > spiritEnd)
        d.horizontal(source_sprites[6], hpEnd, hpEnd + 5);
    if (s.spiritMax)
        d.horizontal(source_sprites[2], spiritEnd, spiritEnd + 5);
    d.horizontal(source_sprites[9], 64, fillEnd(s.hp, s.hpMax, hpEnd));
    d.horizontal(source_sprites[8], 64, fillEnd(s.spirit, s.spiritMax, spiritEnd));

    if (s.flags & DodSamSoulMeter)
    {
        const float width = .062f * std::min(s.soulMeterPermille, 1000u);
        d.sprite({90, 27.5f, 90 + width, 28.5f, 233, 7, 237, 8, 2, 0x7f7f7f7fu});
    }
    if (s.flags & DodSamSoulCount)
        number(d, s.redSouls, false);

    Sprite orb = source_sprites[13];
    if (s.flags & DodSamOniActive)
        orb.tint = 0x7fc0a0c0u;
    d.sprite(orb);
    if (s.flags & DodSamPurpleSouls)
    {
        // Source capture contains the first four lit sockets. The fifth lies
        // at the last empty socket on the same frame art.
        constexpr Sprite fifth{62, 28, 70, 32, 166.5f, 3.5f, 173.5f, 11, 3, 0x7fc0c0c0u};
        const std::array<Sprite, 5> sockets{source_sprites[17], source_sprites[16],
            source_sprites[15], source_sprites[14], fifth};
        for (unsigned i = 0; i < std::min(s.purpleSouls, 5u); ++i)
            d.sprite(sockets[i]);
    }
    if (s.flags & DodSamArrows)
    {
        d.sprite(source_sprites[0]);
        d.sprite(source_sprites[11]);
        if (s.flags & DodSamArrowsInfinite)
            infinity(d);
        else
            number(d, s.arrows, true);
    }
}

// Weapon switch (2026-11-12, as the Dante mod's switch HUD): the Oni3 item image of the weapon now
// in hand - 0 Kuga (item0f2), 1 Tensou (item0f1), 2 true sword (item0f8) - in a framed box under the
// plate, shown 1.2 s after the change and faded over the last 0.24 s.
inline void renderWeapon(uint32_t weapon, float age, ImVec2 display)
{
    if (weapon > 2 || age < 0 || display.x <= 0 || display.y <= 0)
        return;
    const float opacity = std::clamp((1.2f - age) / .24f, 0.0f, 1.0f);
    if (opacity <= 0)
        return;
    Draw d{ImGui::GetForegroundDrawList(), {}, {display.x / 512.0f, display.y / 224.0f}};
    // A little more opaque than the Dante boxes (205): the item art is dark and the native
    // reconstruction flashes white behind it on a Kuga <-> Tensou change.
    const unsigned alpha = unsigned(opacity * 235.0f);
    constexpr float left = 16, top = 38, right = 76, bottom = 62;
    const float round = 3.0f * d.scale.y;
    d.list->AddRectFilled(d.point(left, top), d.point(right, bottom), IM_COL32(19, 16, 17, alpha), round);
    d.list->AddRect(d.point(left, top), d.point(right, bottom), IM_COL32(112, 91, 70, alpha), round);
    using namespace dod_samanosuke_art;
    const auto draw = [&](const auto &image, unsigned width, unsigned height) {
        const float s = std::min(56.0f / float(width), 22.0f / float(height));
        const float x = (left + right) * .5f - width * s * .5f, y = (top + bottom) * .5f - height * s * .5f;
        for (const auto &r : image)
        {
            const unsigned a = unsigned(float(r.color >> 24) * opacity);
            if (!a)
                continue;
            d.list->AddRectFilled(d.point(x + r.x * s, y + r.y * s), d.point(x + (r.x + r.width) * s, y + (r.y + 1) * s),
                (r.color & 0x00ffffffu) | (a << 24));
        }
    };
    if (weapon == 1)
        draw(tensou_icon0, tensou_icon0_width, tensou_icon0_height);
    else if (weapon == 2)
        draw(true_icon0, true_icon0_width, true_icon0_height);
    else
        draw(kuga_icon0, kuga_icon0_width, kuga_icon0_height);
}

inline bool validEquipmentBounds(const DodSamanosukeEquipmentSnapshot &s)
{
    return std::isfinite(s.left) && std::isfinite(s.top) && std::isfinite(s.right) &&
        std::isfinite(s.bottom) && s.left >= 0 && s.top >= 0 && s.right <= 512 && s.bottom <= 224 &&
        s.right - s.left >= 132 && s.bottom - s.top >= 36;
}

inline void renderEquipment(const DodSamanosukeEquipmentSnapshot &s, ImVec2 display, ImFont *font)
{
    if (!s.visible || !validEquipmentBounds(s) || !font)
        return;
    // The native equipment menu retains a centered 4:3 viewport in DoD.
    const float width = std::min(display.x, display.y * (4.0f / 3.0f));
    Draw d{ImGui::GetForegroundDrawList(), {(display.x - width) * .5f, 0}, {width / 512, display.y / 224}};
    d.list->PushClipRect(d.point(s.left, s.top), d.point(s.right, s.bottom), true);
    d.list->AddRectFilled(d.point(s.left, s.top), d.point(s.right, s.bottom), IM_COL32(19, 23, 25, 255));
    const float left = s.left + 5;
    const float top = s.top + 4;
    const float iconScale = std::min(.75f, (s.bottom - s.top - 8) / 48);
    using namespace dod_samanosuke_art;
    switch (s.icon)
    {
        case 1: d.runs(kuga_icon1, left, top, iconScale); break;
        case 2: d.runs(kuga_icon2, left, top, iconScale); break;
        case 3: d.runs(kuga_icon3, left, top, iconScale); break;
        default: d.runs(kuga_icon0, left, top, iconScale); break;
    }
    const float textX = left + 72;
    d.runs(kuga_label, textX, top, .52f);
    d.runs(sam_label, textX + 34, top + 1, .45f);
    char stats[112]{};
    size_t pos = 0;
    if (s.flags & DodSamEquipmentLevel)
        pos += std::snprintf(stats + pos, sizeof(stats) - pos, "Lv %u  ", s.level);
    if (s.flags & DodSamEquipmentAttack)
        pos += std::snprintf(stats + pos, sizeof(stats) - pos, "ATK %u  ", s.attack);
    if (s.flags & DodSamEquipmentSpiritCost)
        std::snprintf(stats + pos, sizeof(stats) - pos, "MP %u", s.spiritCost);
    d.list->AddText(font, 6.0f * d.scale.y, d.point(textX, top + 13), IM_COL32_WHITE, stats);
    d.list->PopClipRect();
}
}
