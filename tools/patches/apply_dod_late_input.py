"""Reapply DoD's guarded native late-input hook after regenerating runner.

No handshake, packet length, mappings, pressure policy or game timing is replaced.
The helper in lib/ps2_pad.cpp independently acknowledges short presses.
"""
from pathlib import Path
import argparse

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('runner',type=Path)
    args=ap.parse_args()
    p=args.runner/'FUN_001312e0_0x1312e0.cpp'
    s=p.read_text(encoding='utf-8-sig')
    declaration='extern void dodRefreshNativePad(uint8_t*, uint32_t, uint32_t, uint32_t);'
    hook='''label_131370:
    // [DoD] Fresh host data only after the original successful native read.
    dodRefreshNativePad(rdram, GPR_U32(ctx, 16), GPR_U32(ctx, 17), GPR_U32(ctx, 2));'''
    instruction='// 0x131370: 0x92060029  lbu         $a2, 0x29($s0)'
    if s.count(instruction)!=1 or s.count('label_131370:')!=1:
        raise RuntimeError('Unrecognized native pad mapper; review before patching')
    if hook in s and declaration in s:
        print('Already applied:',p.name); return
    if 'dodRefreshNativePad' in s:
        raise RuntimeError('Incomplete or unknown existing hook')
    if s.count('#include "ps2_runtime.h"')!=1:
        raise RuntimeError('Unrecognized runtime include')
    s=s.replace('#include "ps2_runtime.h"','#include "ps2_runtime.h"\n'+declaration,1)
    s=s.replace('label_131370:',hook,1)
    p.write_text(s,encoding='utf-8',newline='\n')
    print('Patched:',p.name)

if __name__=='__main__': main()
