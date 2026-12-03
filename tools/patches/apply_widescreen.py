"""Reapply DoD's optional Hor+ projection after regenerating EE C++.

Usage: python -I tools/patches/apply_widescreen.py <runtime/src/runner>
Reference: nemesis2000 / Arapapa, PCSX2 SLPM-66275_BD17248E.pnach.
Only the projection / clipping constants change, each behind dodwide::enabled (src/lib/gs/dod_widescreen.h,
dod.ini aspect=16:9); this build's own registers stay (0x167f58 uses v1, the pnach's v0 does not apply).
Every duplicated entry body is patched. Idempotent.
"""
import json, re, sys
from pathlib import Path

runner = Path(sys.argv[1])
patches = {
    '12f8a0': ('16204', '16153'), '12f8a8': ('52429', '39321'),
    '12fa78': ('16204', '16153'), '12fa80': ('52429', '39321'),
    '167f58': ('16204', '16153'), '167f5c': ('52429', '39321'),
    '12f9e0': ('17658', '17703'), '12faf0': ('50080', '50134'),
}
hits = {k: [] for k in patches}
for p in sorted(runner.glob('*.cpp')):
    if not p.name.startswith(('FUN_0012f', 'entry_0012f', 'FUN_00167', 'entry_00167')):
        continue
    original = p.read_text(encoding='utf-8-sig')
    text = original
    for addr, (old, new) in patches.items():
        pattern = rf'(// 0x{addr}: [^\n]+\n\s*ctx->pc = [^\n]+\n)([^\n]+)'

        def change(m):
            statement = m[2]
            if 'dodwide::enabled' not in statement:
                assert old in statement, (p.name, addr, statement)
                statement = statement.replace(old, f'(dodwide::enabled ? {new} : {old})')
            hits[addr].append(p.name)
            return m[1] + statement
        text = re.sub(pattern, change, text)
    if text != original:
        if '#include "../lib/gs/dod_widescreen.h"' not in text:
            text = '#include "../lib/gs/dod_widescreen.h"\n' + text
        p.write_text(text, encoding='utf-8', newline='\r\n')
assert all(hits.values()), hits
print(json.dumps(hits, indent=2))
