"""Reapply the narrowly scoped story-CG hooks after regenerating runner sources.

Usage: python -I tools/patches/apply_cg_progressive.py <runtime/src/runner>
The helper dod_cg_progressive.h must already be present. Idempotent and refuses
unknown instruction text; unrelated generated files are not touched.
"""
import argparse
from pathlib import Path

INCLUDE = '#include "dod_cg_progressive.h"'
ROW_OLD = """        // 0x2adbdc: 0xc33021  addu        $a2, $a2, $v1 (Delay Slot)
        SET_GPR_S32(ctx, 6, (int32_t)ADD32(GPR_U32(ctx, 6), GPR_U32(ctx, 3)));"""
ROW_NEW = """        // 0x2adbdc: 0xc33021  addu        $a2, $a2, $v1 (Delay Slot)
        // [DoD] Both framebuffer chains sample even rows; keep their destinations.
        if (dodCgKeepOriginalRowOffset(rdram))
            SET_GPR_S32(ctx, 6, (int32_t)ADD32(GPR_U32(ctx, 6), GPR_U32(ctx, 3)));"""
TRACE_OLD = """    // 0x2ad7b8: 0x8c530018  lw          $s3, 0x18($v0)
    ctx->pc = 0x2ad7b8u;
    SET_GPR_S32(ctx, 19, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 24)));"""
TRACE_V293 = TRACE_OLD + '\n    dodCgTraceSubmit(rdram, ctx); // [DoD] DOD_CG_TRACE only.'
TRACE_NEW = TRACE_OLD + '\n    dodCgSubmit(rdram, ctx); // [DoD] Guarded progressive-CG cadence and optional trace.'
END_OLD = "label_2ad8c0:"
END_NEW = END_OLD + "\n    dodpcsx2::cgSubmit(0, false); // [DoD] End cadence before player cleanup / 3D."


def patched(text, old, new):
    if new not in text:
        if text.count(old) != 1:
            raise ValueError("Expected exactly one matching original instruction")
        text = text.replace(old, new, 1)
    if INCLUDE not in text:
        anchor = '#include "ps2_runtime.h"'
        if text.count(anchor) != 1:
            raise ValueError("Missing runtime include")
        text = text.replace(anchor, anchor + "\n" + INCLUDE, 1)
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path)
    args = parser.parse_args()
    if not (args.runner / "dod_cg_progressive.h").is_file():
        raise SystemExit("Missing dod_cg_progressive.h; restore the helper first")
    changes = []
    for name, old, new in [
        ("FUN_002ad970_0x2ad970.cpp", ROW_OLD, ROW_NEW),
        ("FUN_002ad690_0x2ad690.cpp", TRACE_OLD, TRACE_NEW),
    ]:
        path = args.runner / name
        before = path.read_text(encoding="utf-8")
        text = before.replace(TRACE_V293, TRACE_NEW) if name.startswith("FUN_002ad690") else before
        after = patched(text, old, new)
        if name.startswith("FUN_002ad690"):
            after = patched(after, END_OLD, END_NEW)
        changes.append((path, before, after))
    for path, before, after in changes:
        if before != after:
            path.write_text(after, encoding="utf-8")
            print(f"Patched {path.name}")
        else:
            print(f"Already applied: {path.name}")


if __name__ == "__main__":
    main()
