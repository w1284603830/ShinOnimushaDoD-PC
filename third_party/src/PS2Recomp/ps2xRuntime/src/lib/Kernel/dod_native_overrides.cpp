// [DoD 2026-11-22] Hybrid recomp + decomp: registers the native bodies of dod_native_bodies.h over the generated
// functions (their entries and internal resume PCs) once the dispatch table is final. Each body falls back to the
// generated function for anything outside its ordinary-RAM case. Switches (tests):
//   DOD_NATIVE=0                       all generated code (no override is installed)
//   DOD_MATRIX_REFERENCE=1             0x105080 generated     DOD_MATRIX_COMPARE=1      every call checked against it
//   DOD_DMA_TAG_REFERENCE=1            0x178CB0 generated
//   DOD_TABLE_LINK_REFERENCE=1         0x13EAE0 generated     DOD_TABLE_LINK_COMPARE=1  every call checked against it
// A compare run executes the generated function on the real state (it alone talks to the scheduler) and replays the
// native body on a shadow copy with the same exit point; a difference stops the game with an exception.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>
#include "ps2_runtime_macros.h"
#include "ps2_runtime.h"
#include <ps2_recompiled_functions.h>
#include "dod_native_bodies.h"

namespace
{
bool envSet(const char *name)
{
    const char *v = std::getenv(name);
    return v && *v && *v != '0';
}

std::vector<uint8_t> &shadowRam()
{
    static std::vector<uint8_t> shadow(PS2_RAM_SIZE);
    return shadow;
}

void matrixEntry(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    using namespace dodnative::matrix;
    static const bool compare = envSet("DOD_MATRIX_COMPARE");
    if (!ordinaryRam(ctx))
        return FUN_00105080_0x105080(rdram, ctx, runtime);
    if (!compare)
    {
        run(rdram, ctx, runtime);
        return;
    }
    // Run only one real scheduler. Replay its exit point on an isolated copy.
    auto &shadow = shadowRam();
    R5900Context trial;
    std::memcpy(&trial, ctx, sizeof(trial));
    const bool resume = ctx->pc == kResume;
    const auto bytes = (resume ? GPR_U32(ctx, 7) : 4u) * 16u;
    const auto dst = GPR_U32(ctx, 4) & ~15u, src = GPR_U32(ctx, 6) & ~15u;
    if (!resume)
    {
        const auto base = GPR_U32(ctx, 5) & ~15u;
        std::memcpy(shadow.data() + base, rdram + base, 64);
    }
    std::memcpy(shadow.data() + src, rdram + src, bytes);
    std::memcpy(shadow.data() + dst, rdram + dst, bytes);
    FUN_00105080_0x105080(rdram, ctx, runtime);
    multiply(shadow.data(), &trial, [&](unsigned left) { return left == GPR_U32(ctx, 7); });
    if (std::memcmp(ctx, &trial, sizeof(trial)) || std::memcmp(rdram + dst, shadow.data() + dst, bytes))
        throw std::runtime_error("0x105080 native/generated mismatch");
    static unsigned checked = 0;
    if ((++checked & (checked - 1)) == 0)
        std::fprintf(stderr, "[matrix-compare] %u calls matched\n", checked);
}

void dmaTagsEntry(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    if (!dodnative::dmatags::run(rdram, ctx, runtime))
        FUN_00178cb0_0x178cb0(rdram, ctx, runtime);
}

// Compare mode: a scheduler that answers "due" exactly where the real run stopped.
struct ReplayCheckpoints
{
    const R5900Context *real = nullptr;
    bool eeCheckpointDue() const
    {
        // The real run stopped at the resume PC with a1 = the next slot; stop the replay at the same slot.
        return real->pc == dodnative::tablelinks::kResume && replay && GPR_U32(replay, 5) == GPR_U32(real, 5);
    }
    const R5900Context *replay = nullptr;
};

void tableLinksEntry(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    using namespace dodnative::tablelinks;
    static const bool compare = envSet("DOD_TABLE_LINK_COMPARE");
    if (!compare)
    {
        if (!run(rdram, ctx, runtime))
            FUN_0013eae0_0x13eae0(rdram, ctx, runtime);
        return;
    }
    // The touched range: the table's words, its buffer slots and the list itself (known only after the entry reads).
    auto &shadow = shadowRam();
    R5900Context trial;
    std::memcpy(&trial, ctx, sizeof(trial));
    uint32_t lo = 0u, hi = 0u;
    if (ctx->pc == kResume)
        lo = GPR_U32(ctx, 5), hi = GPR_U32(ctx, 4);
    else
    {
        const uint32_t table = GPR_U32(ctx, 4);
        if ((table & 3u) || table > PS2_RAM_SIZE - 16u || table + 4u * 256u > PS2_RAM_SIZE)
            return FUN_0013eae0_0x13eae0(rdram, ctx, runtime);
        uint32_t buffer = 0u, count = 0u;
        std::memcpy(&buffer, rdram + table + 4u * rdram[0x817724u], 4);
        std::memcpy(&count, rdram + table + 12u, 4);
        if (count == 0u || buffer > PS2_RAM_SIZE || count > (PS2_RAM_SIZE - buffer) / 4u)
            return FUN_0013eae0_0x13eae0(rdram, ctx, runtime);
        std::memcpy(shadow.data() + table, rdram + table, 4u * 256u);
        lo = buffer, hi = buffer + 4u * count;
    }
    if (lo >= hi || hi > PS2_RAM_SIZE)
        return FUN_0013eae0_0x13eae0(rdram, ctx, runtime);
    std::memcpy(shadow.data() + lo, rdram + lo, hi - lo);
    shadow[0x817724u] = rdram[0x817724u];
    FUN_0013eae0_0x13eae0(rdram, ctx, runtime);
    ReplayCheckpoints replay{ctx, &trial};
    const bool handled = run(shadow.data(), &trial, &replay);
    if (!handled || std::memcmp(ctx, &trial, sizeof(trial)) || std::memcmp(rdram + lo, shadow.data() + lo, hi - lo))
        throw std::runtime_error("0x13EAE0 native/generated mismatch");
    static unsigned checked = 0;
    if ((++checked & (checked - 1)) == 0)
        std::fprintf(stderr, "[table-link-compare] %u calls matched\n", checked);
}

void install(PS2Runtime &runtime, uint32_t entry, uint32_t resume, PS2Runtime::RecompiledFunction fn, unsigned &count)
{
    if (runtime.replaceFunction(entry, fn) && runtime.replaceFunction(resume, fn))
        ++count;
}
} // namespace

void dodInstallNativeOverrides(PS2Runtime &runtime)
{
    const char *all = std::getenv("DOD_NATIVE");
    if (all && all[0] == '0')
    {
        std::fprintf(stderr, "[native] off (DOD_NATIVE=0)\n");
        return;
    }
    unsigned count = 0u;
    if (!envSet("DOD_MATRIX_REFERENCE"))
        install(runtime, dodnative::matrix::kEntry, dodnative::matrix::kResume, &matrixEntry, count);
    if (!envSet("DOD_DMA_TAG_REFERENCE"))
        install(runtime, dodnative::dmatags::kEntry, dodnative::dmatags::kResume, &dmaTagsEntry, count);
    if (!envSet("DOD_TABLE_LINK_REFERENCE"))
        install(runtime, dodnative::tablelinks::kEntry, dodnative::tablelinks::kResume, &tableLinksEntry, count);
    std::fprintf(stderr, "[native] %u guest functions run native C++ (0x105080 matrix, 0x178CB0 DMA tags, "
                         "0x13EAE0 free lists; DOD_NATIVE=0 off)\n", count);
}
