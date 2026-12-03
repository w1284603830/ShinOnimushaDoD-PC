#pragma once

#include <cstdint>

// Thread-safe DLL extension. The DLL copies the submission before returning.
// A generation identifies one continuous period of ownership by a character.
struct DodDanteHudSnapshot
{
    uint32_t version = 1;
    uint32_t size = sizeof(DodDanteHudSnapshot);
    uint32_t character = 0; // 0: native HUD, 1: Dante
    uint32_t generation = 0;
    uint32_t visible = 0;
    uint32_t hp = 0;
    uint32_t hpMax = 0;
    uint32_t dt = 0;
    uint32_t dtMax = 0;
    uint32_t dtUnlocked = 0;
    uint32_t dtActive = 0;
    uint32_t rank = 0; // 0: hidden, 1..7: D..SSS
    uint32_t rankFill = 0; // 0..1000
    uint32_t melee = UINT32_MAX; // 0: Rebellion, 1: Cerberus
    uint32_t gun = UINT32_MAX; // 0: shotgun, 1: Ebony & Ivory
};

static_assert(sizeof(DodDanteHudSnapshot) == 15 * sizeof(uint32_t));

// Callers resolve these exports with GetProcAddress. Bridge.cpp owns the
// exported C definitions, as it does for the main pcsx2gs_get_api entry point.
using DodDanteHudSubmitFn = void (*)(const DodDanteHudSnapshot *snapshot);
// A recent GS field actually drew the replacement for this generation.
using DodDanteHudOwnsGenerationFn = uint32_t (*)(uint32_t generation);
