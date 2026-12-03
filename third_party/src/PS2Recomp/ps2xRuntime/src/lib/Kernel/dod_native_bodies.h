#pragma once
// [DoD 2026-11-22] Hybrid recomp + decomp: native C++ bodies for hot guest functions whose inputs, outputs and side
// effects are fully known. Each body runs the function's ordinary-RAM case exactly as the generated code would leave
// guest state - registers, memory, the VU0 state the game can read, and every scheduler checkpoint (it stops and
// resumes at the same guest PC) - and returns false for anything else, which the generated code then runs.
//
// The bodies are templates on the runtime type so the differential tests (work/hybrid-perf-20261122/stage2) can run
// them against the generated functions with a scripted scheduler. dod_native_overrides.cpp registers them over the
// generated functions at startup (entry and internal resume PCs), so a regenerated runner keeps them.
//
// Needs ps2_runtime_macros.h, <cstring>, <immintrin.h> before inclusion.

namespace dodnative
{
// ---------------------------------------------------------------------------------------------------------------
// 0x105080: 4x4 matrix product (VU0 macro mode), dst[i] = M * src[i] for 4 rows; vf4..7 = M, loop at 0x105094.
// Moved here unchanged from the generated file's GPT 2026-11-22 version (work/hybrid-perf-20261122: matrix_diff).
namespace matrix
{
inline constexpr uint32_t kEntry = 0x105080u, kResume = 0x105094u;

inline bool ordinaryRam(const R5900Context *ctx)
{
    const bool resume = ctx->pc == kResume;
    const unsigned rows = resume ? GPR_U32(ctx, 7) : 4u;
    return rows >= 1 && rows <= 4 &&
           (resume || GPR_U32(ctx, 5) <= PS2_RAM_SIZE - 64u) &&
           GPR_U32(ctx, 6) <= PS2_RAM_SIZE - rows * 16u &&
           GPR_U32(ctx, 4) <= PS2_RAM_SIZE - rows * 16u;
}

template <class Checkpoint>
void multiply(uint8_t *ram, R5900Context *ctx, Checkpoint checkpoint)
{
    if (ctx->pc != kResume)
    {
        std::memcpy(&ctx->vu0_vf[4], ram + (GPR_U32(ctx, 5) & ~15u), 64);
        SET_GPR_S32(ctx, 7, 4);
    }
    // vf4..7 are latched once. The right operand is read one row at a time
    // because the destination and either source may overlap.
    unsigned rows = GPR_U32(ctx, 7);
    do
    {
        const unsigned src = GPR_U32(ctx, 6), dst = GPR_U32(ctx, 4);
        __m128 v;
        std::memcpy(&v, ram + (src & ~15u), 16);
        const __m128 x = PS2_VMUL(ctx->vu0_vf[4], _mm_shuffle_ps(v, v, 0x00));
        const __m128 y = PS2_VADD(x, PS2_VMUL(ctx->vu0_vf[5], _mm_shuffle_ps(v, v, 0x55)));
        const __m128 z = PS2_VADD(y, PS2_VMUL(ctx->vu0_vf[6], _mm_shuffle_ps(v, v, 0xaa)));
        const __m128 w = PS2_VADD(z, PS2_VMUL(ctx->vu0_vf[7], _mm_shuffle_ps(v, v, 0xff)));
        // Only the sticky zero/sign flags survive the first three instructions.
        const __m128i absMask = _mm_set1_epi32(0x7fffffff);
        auto mag = [&](const __m128 n) { return _mm_and_si128(_mm_castps_si128(n), absMask); };
        const auto smallest = _mm_min_epu32(mag(x), _mm_min_epu32(mag(y), mag(z)));
        const bool anyZero = !_mm_testz_si128(_mm_cmplt_epi32(smallest, _mm_set1_epi32(0x00800000)), _mm_set1_epi32(-1));
        const bool anySign = _mm_movemask_ps(_mm_or_ps(x, _mm_or_ps(y, z))) != 0;
        ctx->vu0_status |= (anyZero ? 0x40 : 0) | (anySign ? 0x80 : 0);
        PS2_VU0_SET_MAC(ctx, w, 15u);
        ctx->vu0_acc = z;
        ctx->vu0_vf[8] = v;
        ctx->vu0_vf[9] = w;
        std::memcpy(ram + (dst & ~15u), &w, 16);
        --rows;
        SET_GPR_S32(ctx, 4, dst + 16u);
        SET_GPR_S32(ctx, 6, src + 16u);
        SET_GPR_S32(ctx, 7, rows);
        ctx->branch_pc = 0x1050b4u;
        ctx->in_delay_slot = false;
        if (rows)
        {
            ctx->pc = kResume;
            if (checkpoint(rows))
                return;
        }
    } while (rows);
    ctx->pc = GPR_U32(ctx, 31);
}

template <class RT>
bool run(uint8_t *ram, R5900Context *ctx, RT *runtime)
{
    if (!ordinaryRam(ctx))
        return false;
    multiply(ram, ctx, [&](unsigned) { return runtime->eeCheckpointDue(); });
    return true;
}
} // namespace matrix

// ---------------------------------------------------------------------------------------------------------------
// 0x178CB0: DMA tag chain, a1 NEXT tags (qwc 0) each pointing at the following qword, then an END tag; loop 0x178CB8.
// Moved here unchanged from the generated file's GPT 2026-11-22 version (work/hybrid-perf-20261122: dma_diff).
namespace dmatags
{
inline constexpr uint32_t kEntry = 0x178cb0u, kResume = 0x178cb8u;

template <class RT>
bool run(uint8_t *rdram, R5900Context *ctx, RT *runtime)
{
    const bool resume = ctx->pc == kResume;
    uint32_t left = resume ? GPR_U32(ctx, 6) : GPR_U32(ctx, 5) - 1;
    uint32_t addr = GPR_U32(ctx, 4);
    // Ordinary RAM only. Invalid counts, wrapped/aliased RAM and device writes
    // retain the original per-instruction memory semantics.
    if (!(left && addr <= PS2_RAM_SIZE - 16u && left <= (PS2_RAM_SIZE - addr - 16u) / 16u))
        return false;
    if (!resume)
        SET_GPR_S32(ctx, 5, 0x20000000);
    const uint64_t control = GPR_U64(ctx, 5);
    for (;;)
    {
        const uint32_t next = addr + 16u;
        const uint64_t tag[2] = {(uint64_t(next) << 32) | control, 0};
        std::memcpy(rdram + addr, tag, sizeof(tag));
        addr = next;
        --left;
        if (!left)
            break;
        SET_GPR_U64(ctx, 3, tag[0]);
        SET_GPR_S32(ctx, 4, addr);
        SET_GPR_S32(ctx, 6, left);
        ctx->in_delay_slot = false;
        ctx->branch_pc = 0x178cd8u;
        ctx->pc = kResume;
        if (runtime->eeCheckpointDue())
            return true;
    }
    const uint64_t endTag[2] = {0x70000000, 0};
    std::memcpy(rdram + addr, endTag, sizeof(endTag));
    SET_GPR_S32(ctx, 3, 0x70000000);
    SET_GPR_S32(ctx, 4, addr);
    SET_GPR_S32(ctx, 6, 0);
    ctx->in_delay_slot = false;
    ctx->branch_pc = 0x178ce8u;
    ctx->pc = GPR_U32(ctx, 31);
    return true;
}
} // namespace dmatags

// ---------------------------------------------------------------------------------------------------------------
// 0x13EAE0: free-list build (Claude 2026-11-22; called four times in a row by the battle drawing setup 0x176C90 at
// 0x176FF4/0x177000/0x17700C/0x177018, each with another table). a0 = table: buffer = table[byte 0x817724] (the
// double-buffer index), table+8 = buffer, then each of the table+0xC words points at the next one and the last is 0.
//   13eae0 lui at,0x81 / lbu v1,0x7724(at) / sll v1,2 / addu v1,a0,v1 / lw a1,0(v1) / sw a1,8(a0) / lw v1,0xc(a0)
//   13eafc sll v1,2 / addu a0,a1,v1
//   13eb08 addiu v1,a1,4 / sw v1,0(a1) / addiu a1,a1,4 / nop / nop / bne a1,a0,13eb08 (checkpoint, resume here)
//   13eb24 jr ra / sw zero,-4(a1)
// A count of 0 would loop until the address wraps: left to the generated code, as is anything outside ordinary RAM.
namespace tablelinks
{
inline constexpr uint32_t kEntry = 0x13eae0u, kResume = 0x13eb08u;

template <class RT>
bool run(uint8_t *ram, R5900Context *ctx, RT *runtime)
{
    uint32_t cur = 0u, end = 0u;
    const bool resume = ctx->pc == kResume;
    if (resume)
    {
        cur = GPR_U32(ctx, 5);
        end = GPR_U32(ctx, 4);
        if ((cur & 3u) || cur >= end || ((end - cur) & 3u) || end > PS2_RAM_SIZE)
            return false;
    }
    else
    {
        const uint32_t table = GPR_U32(ctx, 4);
        if ((table & 3u) || table > PS2_RAM_SIZE - 16u)
            return false;
        const uint32_t slot = table + 4u * ram[0x817724u];
        if (slot > PS2_RAM_SIZE - 4u)
            return false;
        uint32_t count = 0u;
        std::memcpy(&cur, ram + slot, 4);
        // The count is read after the store to table+8 (a different word), so reading it first is the same.
        std::memcpy(&count, ram + table + 12u, 4);
        end = cur + (count << 2);
        if ((cur & 3u) || count == 0u || cur >= end || end > PS2_RAM_SIZE)
            return false;
        std::memcpy(ram + table + 8u, &cur, 4);
        SET_GPR_S32(ctx, 1, 0x00810000);
        SET_GPR_S32(ctx, 4, end);
        // v1 is overwritten by the first loop pass before any checkpoint can see it.
    }
    for (;;)
    {
        const uint32_t next = cur + 4u;
        std::memcpy(ram + cur, &next, 4);
        cur = next;
        SET_GPR_S32(ctx, 3, next);
        SET_GPR_S32(ctx, 5, next);
        if (cur == end)
            break;
        ctx->pc = kResume;
        if (runtime->eeCheckpointDue())
            return true;
    }
    const uint32_t zero = 0u;
    std::memcpy(ram + end - 4u, &zero, 4);
    ctx->in_delay_slot = false;
    ctx->branch_pc = 0x13eb24u;
    ctx->pc = GPR_U32(ctx, 31);
    return true;
}
} // namespace tablelinks
} // namespace dodnative
