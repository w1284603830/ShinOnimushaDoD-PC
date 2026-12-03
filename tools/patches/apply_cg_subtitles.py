"""Load the prologue movie's native subtitles in Japanese-voice mode: Chinese editions only.

Usage: python -I tools/patches/apply_cg_subtitles.py <runtime/src/runner>
FUN_00326cb0 returns without loading the subtitle file of movie 104 (the prologue) when the voice language is
Japanese, because the Japanese release burns that text into the video as calligraphy. A translation that puts its text
in the native subtitle file needs that file loaded: at 0x326d48 BNE a0,v1,+9 becomes BEQ zero,zero,+9 in this one
Japanese-language arm (other languages, timing and the subtitle switch are unchanged). The Chinese editions' own ELF
carries the same one-instruction change. prepare_game.py applies this only for those editions; on the Japanese disc
it would draw the Japanese subtitle file over the calligraphy. Both generated entry bodies are patched. Idempotent.
"""
import sys
from pathlib import Path

runner = Path(sys.argv[1])
NAMES = ['FUN_00326cb0_0x326cb0.cpp', 'entry_00326d40_0x326d40.cpp']
OLD_EXPR = 'const bool branch_taken_0x326d48 = (GPR_U64(ctx, 4) != GPR_U64(ctx, 3));'
NEW_EXPR = 'const bool branch_taken_0x326d48 = true; // [DoD-CN] Include the prologue subtitle file.'
for name in NAMES:
    p = runner / name
    s = p.read_bytes().decode('utf-8-sig')
    if NEW_EXPR not in s:
        assert s.count(OLD_EXPR) == 1, (p, 'unexpected branch body')
        s = s.replace(OLD_EXPR, NEW_EXPR)
        s = s.replace('// 0x326d48: 0x14830009  bne         $a0, $v1, . + 4 + (0x9 << 2)',
                      '// 0x326d48: [DoD-CN] 0x10000009 beq $zero,$zero,+9; original 0x14830009')
        p.write_bytes(s.encode('utf-8'))
        print('applied: ' + name)
    else:
        print('already applied: ' + name)
    assert s.count(NEW_EXPR) == 1
