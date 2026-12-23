"""Build xcx-builder: toolchain/builder/xcx-builder[.exe] from tools/xcx_builder (Rust).

Compiles the parallel Switch NSP/XCI/BKTR RomFS merger and hardware SHA-256 binary in release mode
and copies it to toolchain/builder/ where tools/extract.py, tools/make_release.py and
tools/make_release_linux.py pick it up.

  python tools/build_builder.py [--out DIR]
"""

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CRATE = ROOT / 'tools' / 'xcx_builder'
WIN = os.name == 'nt'
EXE = 'xcx-builder.exe' if WIN else 'xcx-builder'


def identity():
    """sha256 over the Rust crate's manifest, lockfile and sources."""
    h = hashlib.sha256()
    files = [Path(__file__).resolve(), CRATE / 'Cargo.toml']
    if (CRATE / 'Cargo.lock').is_file():
        files.append(CRATE / 'Cargo.lock')
    files.extend(sorted((CRATE / 'src').rglob('*.rs')))
    for f in files:
        h.update(f'{f.relative_to(ROOT).as_posix()}\0{hashlib.sha256(f.read_bytes()).hexdigest()}\n'.encode())
    return h.hexdigest()


def find_cargo():
    found = shutil.which('cargo')
    if found:
        return Path(found)
    home = Path.home() / '.cargo' / 'bin' / ('cargo.exe' if WIN else 'cargo')
    if home.is_file():
        return home
    return None


def find_vcvars():
    if not WIN or shutil.which('link.exe'):
        return None
    for base in (Path(r'C:\Program Files\Microsoft Visual Studio'),
                 Path(r'C:\Program Files (x86)\Microsoft Visual Studio')):
        if not base.is_dir():
            continue
        for vc in sorted(base.glob('*/*/VC/Auxiliary/Build/vcvars64.bat'), reverse=True):
            return vc
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--out', type=Path, default=ROOT / 'toolchain' / 'builder')
    a = ap.parse_args()

    cargo = find_cargo()
    if not cargo:
        sys.exit('build_builder: cargo not found on PATH or in ~/.cargo/bin')

    manifest = CRATE / 'Cargo.toml'
    vcvars = find_vcvars()
    if vcvars:
        cmd = f'call "{vcvars}" >nul && "{cargo}" build --release --locked --manifest-path "{manifest}"'
        subprocess.run(cmd, shell=True, check=True)
    else:
        subprocess.run([str(cargo), 'build', '--release', '--locked', '--manifest-path', str(manifest)], check=True)

    built = CRATE / 'target' / 'release' / EXE
    if not built.is_file():
        sys.exit(f'build_builder: expected binary not found at {built}')

    a.out.mkdir(parents=True, exist_ok=True)
    dst = a.out / EXE
    shutil.copy2(built, dst)
    (a.out / 'identity.txt').write_text(identity() + '\n', encoding='utf-8')
    print(f'build_builder: wrote {dst} ({dst.stat().st_size / (1 << 20):.2f} MiB)')


if __name__ == '__main__':
    main()
