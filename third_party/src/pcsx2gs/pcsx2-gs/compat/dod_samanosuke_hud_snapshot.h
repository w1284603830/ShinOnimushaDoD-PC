#pragma once

#include <cstdint>

enum DodSamanosukeHudFlag : uint32_t
{
    DodSamSoulCount = 1u << 0,
    DodSamSoulMeter = 1u << 1,
    DodSamPurpleSouls = 1u << 2,
    DodSamOniActive = 1u << 3,
    DodSamArrows = 1u << 4,
    // Unlimited stock (SK2 user decision): draw infinity instead of digits.
    DodSamArrowsInfinite = 1u << 5
};

// Independent versioned ABI. The renderer copies each submission synchronously.
struct DodSamanosukeHudSnapshot
{
    uint32_t version = 1;
    uint32_t size = sizeof(DodSamanosukeHudSnapshot);
    uint32_t generation = 0;
    uint32_t visible = 0;
    uint32_t hp = 0;
    uint32_t hpMax = 0;
    uint32_t spirit = 0;
    uint32_t spiritMax = 0;
    uint32_t flags = 0;
    uint32_t redSouls = 0;
    uint32_t soulMeterPermille = 0;
    uint32_t purpleSouls = 0;
    uint32_t arrows = 0;
};

enum DodSamanosukeEquipmentFlag : uint32_t
{
    DodSamEquipmentLevel = 1u << 0,
    DodSamEquipmentAttack = 1u << 1,
    DodSamEquipmentSpiritCost = 1u << 2
};

// Use only from a positively identified DoD equipment-detail context. Bounds
// are the destination game's 512x224 native menu coordinates, including the
// native label/icon region the caller is replacing. Visible=0 releases it.
struct DodSamanosukeEquipmentSnapshot
{
    uint32_t version = 1;
    uint32_t size = sizeof(DodSamanosukeEquipmentSnapshot);
    uint32_t visible = 0;
    uint32_t icon = 0;
    uint32_t flags = 0;
    uint32_t level = 0;
    uint32_t attack = 0;
    uint32_t spiritCost = 0;
    float left = 0;
    float top = 0;
    float right = 0;
    float bottom = 0;
};

static_assert(sizeof(DodSamanosukeHudSnapshot) == 13 * sizeof(uint32_t));
static_assert(sizeof(DodSamanosukeEquipmentSnapshot) == 12 * sizeof(uint32_t));

using DodSamanosukeHudSubmitFn = void (*)(const DodSamanosukeHudSnapshot *snapshot);
using DodSamanosukeHudOwnsGenerationFn = uint32_t (*)(uint32_t generation);
using DodSamanosukeEquipmentSubmitFn = void (*)(const DodSamanosukeEquipmentSnapshot *snapshot);
