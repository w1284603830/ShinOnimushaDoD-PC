"""Reapply the F2 cheat menu's switches to the generated runner sources (after regenerating them).

Usage: python -I tools/patches/apply_dod_cheats.py <runtime/src/runner>

Action Replay codes for SLPM-66275 rewrite 18 game instructions. The recompiled
functions do not read their instructions from RAM, so each of those instructions gets a switch here, read from
g_dodCheats[n] (lib/dod_cheats.cpp; the indexes are dod_cheats.h's DodCheat): off = the original code, on = what the
code's instruction does. Every function that contains the instruction is patched (FUN_ and the entry_ copies).
Idempotent; refuses generated text it does not expect; unrelated files are not touched.
"""
import argparse
import re
from pathlib import Path

DECL = 'extern "C" volatile unsigned char g_dodCheats[32]; // [DoD] F2 cheat menu (lib/dod_cheats.cpp)'
MARK = '// [DoD] cheat '

# (address, cheat index, files): the code writes 00000000 (nop) over a conditional branch, or a branch to the next
# instruction (3345B4: bne $at, $zero, +1): the branch is never taken.
NEVER_TAKEN = [
    ('2b3d50', 0, ['caseD_6_0x2b3ce0.cpp']),
    ('2b3e80', 0, ['entry_002b3e6c_0x2b3e6c.cpp']),
    ('2b26fc', 1, ['FUN_002b2620_0x2b2620.cpp', 'entry_002b2680_0x2b2680.cpp']),
    ('2b26b4', 2, ['FUN_002b2620_0x2b2620.cpp', 'entry_002b2680_0x2b2680.cpp']),
    ('26010c', 3, ['FUN_0025fa70_0x25fa70.cpp', 'entry_002600b8_0x2600b8.cpp']),
    ('260190', 3, ['FUN_0025fa70_0x25fa70.cpp', 'entry_00260168_0x260168.cpp']),
    ('26029c', 3, ['FUN_0025fa70_0x25fa70.cpp', 'entry_00260278_0x260278.cpp']),
    ('25f14c', 6, ['FUN_0025edc0_0x25edc0.cpp', 'entry_0025f140_0x25f140.cpp']),
    ('25f114', 7, ['FUN_0025edc0_0x25edc0.cpp', 'entry_0025f108_0x25f108.cpp']),
    ('25f2c8', 8, ['FUN_0025edc0_0x25edc0.cpp', 'entry_0025f2a8_0x25f2a8.cpp']),
    ('2f22c8', 10, ['FUN_002f22a0_0x2f22a0.cpp']),
    ('2f231c', 10, ['FUN_002f22a0_0x2f22a0.cpp', 'entry_002f22ec_0x2f22ec.cpp']),
    ('3345b4', 11, ['FUN_003344c0_0x3344c0.cpp', 'entry_00334550_0x334550.cpp']),
]

# Exact instruction blocks: (files, original, patched).
BLOCKS = [
    # 2B3694 addiu $v0, $v0, 1 -> nop (cheat 4: the chain counter does not count up)
    (['entry_002b3650_0x2b3650.cpp'],
     '    // 0x2b3694: 0x24420001  addiu       $v0, $v0, 0x1\n'
     '    ctx->pc = 0x2b3694u;\n'
     '    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 2), 1));\n',
     '    // 0x2b3694: 0x24420001  addiu       $v0, $v0, 0x1\n'
     '    ctx->pc = 0x2b3694u;\n'
     '    if (!g_dodCheats[4]) { // [DoD] cheat 4: nop\n'
     '        SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 2), 1));\n'
     '    }\n'),
    # 362AF8 subu $v1, $v1, $a1 -> nop (cheat 12: upgrading does not use the souls)
    (['FUN_00362810_0x362810.cpp', 'entry_00362af4_0x362af4.cpp'],
     '    // 0x362af8: 0x651823  subu        $v1, $v1, $a1\n'
     '    ctx->pc = 0x362af8u;\n'
     '    SET_GPR_S32(ctx, 3, (int32_t)SUB32(GPR_U32(ctx, 3), GPR_U32(ctx, 5)));\n',
     '    // 0x362af8: 0x651823  subu        $v1, $v1, $a1\n'
     '    ctx->pc = 0x362af8u;\n'
     '    if (!g_dodCheats[12]) { // [DoD] cheat 12: nop\n'
     '        SET_GPR_S32(ctx, 3, (int32_t)SUB32(GPR_U32(ctx, 3), GPR_U32(ctx, 5)));\n'
     '    }\n'),
    # 362B0C lhu $v1, 0xA($s1) -> lhu $v1, 0x8($s1) (cheat 13: one allotment levels up)
    (['FUN_00362810_0x362810.cpp', 'entry_00362af4_0x362af4.cpp'],
     '    // 0x362b0c: 0x9623000a  lhu         $v1, 0xA($s1)\n'
     '    ctx->pc = 0x362b0cu;\n'
     '    SET_GPR_ZE32(ctx, 3, (uint16_t)READ16(ADD32(GPR_U32(ctx, 17), 10)));\n',
     '    // 0x362b0c: 0x9623000a  lhu         $v1, 0xA($s1)\n'
     '    ctx->pc = 0x362b0cu;\n'
     '    SET_GPR_ZE32(ctx, 3, (uint16_t)READ16(ADD32(GPR_U32(ctx, 17), g_dodCheats[13] ? 8 : 10))); // [DoD] cheat 13: lhu $v1, 0x8($s1)\n'),
    # 329940 lhu $v1, 0x3C($t0) -> addiu $v1, $zero, 99 (cheat 14: skill points 99)
    (['FUN_00329850_0x329850.cpp', 'entry_00329888_0x329888.cpp'],
     '    // 0x329940: 0x9503003c  lhu         $v1, 0x3C($t0)\n'
     '    ctx->pc = 0x329940u;\n'
     '    SET_GPR_ZE32(ctx, 3, (uint16_t)READ16(ADD32(GPR_U32(ctx, 8), 60)));\n',
     '    // 0x329940: 0x9503003c  lhu         $v1, 0x3C($t0)\n'
     '    ctx->pc = 0x329940u;\n'
     '    if (g_dodCheats[14]) { // [DoD] cheat 14: addiu $v1, $zero, 99\n'
     '        SET_GPR_S32(ctx, 3, 99);\n'
     '    } else {\n'
     '        SET_GPR_ZE32(ctx, 3, (uint16_t)READ16(ADD32(GPR_U32(ctx, 8), 60)));\n'
     '    }\n'),
    # 26005C beqz $v1, 0x2600B8 -> b 0x260084 (cheat 5: lock on, then attack = deflect Issen); the delay slot runs first
    (['FUN_0025fa70_0x25fa70.cpp', 'entry_00260048_0x260048.cpp'],
     '        // 0x260060: 0x26240020  addiu       $a0, $s1, 0x20 (Delay Slot)\n'
     '        SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 17), 32));\n'
     '        ctx->in_delay_slot = false;\n'
     '        if (branch_taken_0x26005c) {\n',
     '        // 0x260060: 0x26240020  addiu       $a0, $s1, 0x20 (Delay Slot)\n'
     '        SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 17), 32));\n'
     '        ctx->in_delay_slot = false;\n'
     '        if (g_dodCheats[5]) { // [DoD] cheat 5: b 0x260084\n'
     '            ctx->pc = 0x260084u;\n'
     '            goto label_260084;\n'
     '        }\n'
     '        if (branch_taken_0x26005c) {\n'),
    (['FUN_0025fa70_0x25fa70.cpp', 'entry_00260048_0x260048.cpp'],
     '    ctx->pc = 0x260084u;\n'
     '    // 0x260084: 0xde440500  ld          $a0, 0x500($s2)\n',
     '    ctx->pc = 0x260084u;\n'
     'label_260084: // [DoD] cheat 5 target\n'
     '    // 0x260084: 0xde440500  ld          $a0, 0x500($s2)\n'),
]


def patch_text(name, text):
    nl = '\r\n' if '\r\n' in text else '\n'
    text = text.replace('\r\n', '\n')
    for addr, cheat, files in NEVER_TAKEN:
        if name not in files:
            continue
        pattern = re.compile(r'^(\s*const bool branch_taken_0x' + addr + r' = )(\(.*\));$', re.M)
        found = pattern.findall(text)
        done = f'&& !g_dodCheats[{cheat}]; {MARK}{cheat}: nop'
        if any(done in line for line in text.splitlines() if f'branch_taken_0x{addr} =' in line):
            continue
        if len(found) != 1:
            raise ValueError(f'{name}: expected one branch at 0x{addr}, found {len(found)}')
        text = pattern.sub(lambda m: f'{m.group(1)}{m.group(2)} {done}', text, count=1)
    for files, old, new in BLOCKS:
        if name not in files or new in text:
            continue
        if text.count(old) != 1:
            raise ValueError(f'{name}: expected the original instruction text exactly once:\n{old}')
        text = text.replace(old, new, 1)
    if DECL not in text:
        anchor = '#include "ps2_runtime.h"'
        if text.count(anchor) != 1:
            raise ValueError(f'{name}: missing the runtime include')
        text = text.replace(anchor, anchor + '\n' + DECL, 1)
    return text.replace('\n', nl)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runner', type=Path)
    args = parser.parse_args()
    names = sorted({f for _, _, files in NEVER_TAKEN for f in files} | {f for files, _, _ in BLOCKS for f in files})
    changes = []
    for name in names:
        path = args.runner / name
        before = path.read_bytes().decode('utf-8')
        changes.append((path, before, patch_text(name, before)))  # every file checked before any is written
    for path, before, after in changes:
        if before != after:
            path.write_bytes(after.encode('utf-8'))
            print(f'Patched {path.name}')
    print(f'{len(names)} files checked, {sum(b != a for _, b, a in changes)} changed')


if __name__ == '__main__':
    main()
