"""Check a Shin Onimusha: Dawn of Dreams disc and generate the game's PC code from it.

usage:
  python -I tools/prepare_game.py check <disc image or ELF>
  python -I tools/prepare_game.py generate <disc image or ELF> [--recomp ps2_recomp.exe] [--boot-files DIR]

check     reads SYSTEM.CNF and the boot ELF (read-only) and says whether the disc is supported (recomp/discs.json).
generate  also puts the Japanese ELF back together from the disc's ELF, runs ps2_recomp on it, writes the generated
          code into the runtime (third_party/src/PS2Recomp/ps2xRuntime/src/runner and include/) and applies the port's
          post-generation patches (tools/patches/). --boot-files copies SYSTEM.CNF, the boot ELF and IMAGE/MODULES (the
          CD root the game boots from) into DIR.
Progress lines start with "STEP"; the last line is "RESULT " + JSON, for the launcher. Nothing is ever written to the
disc image. The code that ps2_recomp generates contains the game's program: keep it on your own machine.
"""
import hashlib, json, os, struct, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'third_party/src/PS2Recomp/ps2xRuntime'
RUNNER = RUNTIME / 'src/runner'
PATCHES = ROOT / 'tools/patches'
DISCS = json.loads((ROOT / 'recomp/discs.json').read_text(encoding='utf-8'))
SECTOR = 2048
RECOMP_CANDIDATES = ['tools/bin/ps2_recomp.exe', 'build/tools/ps2xRecomp/Release/ps2_recomp.exe',
                     'build/tools/ps2xRecomp/ps2_recomp.exe']


class Unsupported(Exception):
    pass


def say(*a):
    print(*a, flush=True)


# --- disc image (ISO9660, read-only) ---
def iso_files(f):
    f.seek(16 * SECTOR)
    pvd = f.read(SECTOR)
    if pvd[1:6] != b'CD001':
        raise Unsupported('not an ISO9660 disc image')
    files = {}

    def walk(lba, size, prefix, depth):
        if depth > 8:
            return
        f.seek(lba * SECTOR)
        data = f.read(size)
        pos = 0
        while pos < len(data):
            n = data[pos]
            if n == 0:
                pos = (pos // SECTOR + 1) * SECTOR
                continue
            rec = data[pos:pos + n]
            pos += n
            elba, esize = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
            name = rec[33:33 + rec[32]]
            if name in (b'\0', b'\1'):
                continue
            name = name.decode('latin-1').split(';')[0]
            if rec[25] & 2:
                walk(elba, esize, prefix + name + '/', depth + 1)
            else:
                files[(prefix + name).upper()] = (elba, esize)
    root = pvd[156:156 + 34]
    walk(struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0], '/', 0)
    return files


def iso_read(f, entry):
    f.seek(entry[0] * SECTOR)
    return f.read(entry[1])


def read_disc(path):
    """(boot name, version, ELF bytes, file table or None) from a disc image or a bare ELF."""
    with open(path, 'rb') as f:
        head = f.read(4)
        if head == b'\x7fELF':
            f.seek(0)
            return Path(path).name.upper(), None, f.read(), None
        files = iso_files(f)
        if '/SYSTEM.CNF' not in files:
            raise Unsupported('no SYSTEM.CNF: not a PlayStation 2 disc')
        cnf = iso_read(f, files['/SYSTEM.CNF']).decode('latin-1')
        boot = ver = None
        for line in cnf.splitlines():
            key, _, value = line.partition('=')
            if key.strip().upper() == 'BOOT2':
                boot = value.strip().split('\\')[-1].split(';')[0].upper()
            elif key.strip().upper() == 'VER':
                ver = value.strip()
        if not boot or '/' + boot not in files:
            raise Unsupported('SYSTEM.CNF names no boot program on this disc')
        return boot, ver, iso_read(f, files['/' + boot]), files


def elf_offset(elf, va):
    phoff = struct.unpack_from('<I', elf, 28)[0]
    size, count = struct.unpack_from('<HH', elf, 42)
    for i in range(count):
        kind, off, vaddr, _, filesz = struct.unpack_from('<5I', elf, phoff + i * size)
        if kind == 1 and vaddr <= va < vaddr + filesz:
            return off + va - vaddr
    raise ValueError(f'{va:#x} is not in a loaded segment')


def identify(path):
    """The Japanese ELF rebuilt from the disc's ELF, and what the disc is. Raises Unsupported."""
    boot, ver, elf, _ = read_disc(path)
    if boot not in DISCS['boot']:
        raise Unsupported(f'boot program {boot} is not Shin Onimusha: Dawn of Dreams (Japan); '
                          f'{DISCS["requirements"]["en"]}')
    if ver is not None and ver != DISCS['version']:
        raise Unsupported(f'disc version {ver}, needs VER {DISCS["version"]}')
    if len(elf) != DISCS['elf']['size'] or elf[:4] != b'\x7fELF':
        raise Unsupported(f'{boot} has a different size ({len(elf)} bytes): not a supported release')
    jp = bytearray(elf)
    changes, edition = [], 'jp'
    for c in DISCS['edition_changes']:
        off = elf_offset(jp, int(c['va'], 16))
        word = struct.unpack_from('<I', jp, off)[0]
        if word == int(c['other'], 16):
            struct.pack_into('<I', jp, off, int(c['jp'], 16))
            changes.append(c)
            edition = c.get('edition', edition)
    jp = bytes(jp)
    if hashlib.sha256(jp).hexdigest() != DISCS['elf']['sha256']:
        raise Unsupported(f'{boot} differs from the Japanese release beyond the known edition changes: '
                          'not a supported release (a modified or other-region disc)')
    return {'boot': boot, 'disc': DISCS['boot'][boot], 'version': ver, 'edition': edition,
            'label': DISCS['editions'][edition], 'changes': [c['va'] for c in changes],
            'elf_sha256': hashlib.sha256(elf).hexdigest()}, jp


# --- generation ---
def find_recomp(arg):
    for c in ([arg] if arg else []) + [str(ROOT / c) for c in RECOMP_CANDIDATES]:
        if c and Path(c).is_file():
            return Path(c)
    raise SystemExit('ps2_recomp.exe not found: build it (build_all.ps1 -Part tools) or pass --recomp')


def clean_generated():
    n = 0
    for p in RUNNER.iterdir():
        if (p.suffix == '.cpp' and ('_0x' in p.name or p.name == 'register_functions.cpp' or p.name.startswith('zz_'))) \
                or p.name in ('dod_prefer_parent_entries.inc', 'generated.json'):
            p.unlink()
            n += 1
    for h in ('ps2_recompiled_functions.h', 'ps2_recompiled_functions_added.h', 'ps2_recompiled_stubs.h'):
        if (RUNTIME / 'include' / h).exists():
            (RUNTIME / 'include' / h).unlink()
    return n


def run_step(args, cwd=ROOT):
    say('  >', ' '.join(str(a) for a in args[1:]))
    r = subprocess.run([str(a) for a in args], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, encoding='utf-8', errors='replace')
    tail = r.stdout.strip().splitlines()[-3:]
    for line in tail:
        say('    ' + line[:200])
    if r.returncode:
        raise SystemExit(f'failed ({r.returncode}): {" ".join(str(a) for a in args)}')


def generate(info, jp_elf, recomp):
    work = ROOT / 'build/generate'
    work.mkdir(parents=True, exist_ok=True)
    elf = work / 'SLPM_662.75'
    elf.write_bytes(jp_elf)
    # ps2_recomp opens files with narrow (ANSI) paths: it runs inside build/generate and gets only paths relative to
    # it, which are ASCII wherever this folder is (e.g. a folder with a Chinese name)
    toml = (ROOT / 'recomp/dod.toml.in').read_text(encoding='utf-8')
    for key, value in (('@ELF@', elf), ('@OUTPUT@', RUNNER), ('@FUNCTIONS@', ROOT / 'recomp/functions.csv')):
        toml = toml.replace(key, Path(os.path.relpath(Path(value).resolve(), work.resolve())).as_posix())
    (work / 'dod.toml').write_text(toml, encoding='utf-8')

    say('STEP 2/4 removing previously generated code')
    say(f'  {clean_generated()} files removed')
    say('STEP 3/4 generating C++ from the ELF (ps2_recomp, a few minutes)')
    t = time.time()
    run_step([Path(recomp).resolve(), 'dod.toml'], cwd=work)
    for h in ('ps2_recompiled_functions.h', 'ps2_recompiled_stubs.h'):
        os.replace(RUNNER / h, RUNTIME / 'include' / h)
    units = sum(1 for p in RUNNER.iterdir() if '_0x' in p.name)
    say(f'  {units} generated files in {time.time() - t:.0f}s')

    say('STEP 4/4 applying the port patches')
    py = sys.executable
    steps = ['apply_cg_progressive.py', 'apply_widescreen.py']
    if info['edition'] == 'zh':
        steps.append('apply_cg_subtitles.py')
    steps += ['apply_dod_cheats.py', 'apply_dod_late_input.py', 'apply_hd_cg.py']
    for s in steps:
        run_step([py, '-I', PATCHES / s, RUNNER])
    run_step([py, '-I', PATCHES / 'prefer_parent_entries.py', RUNNER, RUNNER / 'dod_prefer_parent_entries.inc'])
    stamp = {'elf_sha256': DISCS['elf']['sha256'], 'edition': info['edition'], 'patches': steps,
             'units': units, 'generated': time.strftime('%Y-%m-%d %H:%M:%S')}
    (RUNNER / 'generated.json').write_text(json.dumps(stamp, indent=1), encoding='utf-8')
    return stamp


def copy_boot_files(path, dest):
    boot, _, _, files = read_disc(path)
    if files is None:
        raise SystemExit('--boot-files needs a disc image, not a bare ELF')
    with open(path, 'rb') as f:
        n = 0
        for name, entry in files.items():
            if name == '/SYSTEM.CNF' or name == '/' + boot or name.startswith('/IMAGE/MODULES/'):
                if entry[1] > 16 * 1024 * 1024:
                    continue
                target = Path(dest) / name.lstrip('/')
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(iso_read(f, entry))
                n += 1
    return n


def main():
    try:
        sys.stdout.reconfigure(encoding='utf-8')
    except Exception:
        pass
    args = sys.argv[1:]
    if len(args) < 2 or args[0] not in ('check', 'generate'):
        raise SystemExit(__doc__)
    mode, disc = args[0], args[1]
    opt = lambda k: args[args.index(k) + 1] if k in args else None
    say('STEP 1/4 checking the disc')
    try:
        info, jp_elf = identify(disc)
    except (Unsupported, OSError) as e:
        say('  not supported:', e)
        say('RESULT ' + json.dumps({'ok': False, 'error': str(e), 'requirements': DISCS['requirements']},
                                   ensure_ascii=False))
        return 2
    say(f'  {info["boot"]} ({info["disc"]}), {info["label"]["en"]}'
        + (f'; edition changes at {", ".join(info["changes"])} put back' if info['changes'] else ''))
    if mode == 'generate':
        recomp = find_recomp(opt('--recomp'))
        info['generated'] = generate(info, jp_elf, recomp)
        if opt('--boot-files'):
            say(f'  {copy_boot_files(disc, opt("--boot-files"))} boot files copied to {opt("--boot-files")}')
    say('RESULT ' + json.dumps({'ok': True, **info}, ensure_ascii=False))
    return 0


if __name__ == '__main__':
    sys.exit(main())
