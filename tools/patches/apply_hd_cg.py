"""Reapply the HD movie Delete tail-call guard after regenerating runner sources.

Usage: python -I tools/patches/apply_hd_cg.py <runtime/src/runner>
The MPEG Delete entry hands a movie the HD player owns to dodHdMpegDeleteIfOwned (src/lib/Kernel/Stubs/dod_hd_cg.h)
before the original code runs. Idempotent.
"""
import sys
from pathlib import Path

target = Path(sys.argv[1]) / 'entry_0010b890_0x10b890.cpp'
s = target.read_text(encoding='utf-8-sig')
if 'dodHdMpegDeleteIfOwned' not in s:
    marker = '// Function: entry_0010b890'
    entry = 'void entry_0010b890_0x10b890(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {'
    assert s.count(marker) == 1 and s.count(entry) == 1
    s = s.replace(marker, marker + '\nnamespace ps2_stubs { bool dodHdMpegDeleteIfOwned(uint8_t*, R5900Context*, PS2Runtime*); }')
    s = s.replace(entry, entry + '\n    if (ps2_stubs::dodHdMpegDeleteIfOwned(rdram, ctx, runtime)) return;')
    target.write_text(s, encoding='utf-8', newline='\n')
    print('applied: ' + target.name)
else:
    print('already applied: ' + target.name)
