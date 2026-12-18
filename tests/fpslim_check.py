"""Build and run tests/fpslim_check.c: the FP ops of runtime/simd_fp.h against the same ops of an earlier commit.

The base side's headers come from git (runtime/*.h at the base commit) into build/test/fpslim/base/. The default base
is upstream master before the TotK Recomp codegen ports (the FPCR check in the result branch, the per-thread result
threshold and these slow-path entries, FN(rd) and FN(vrd)), so the check covers all three. Based on TotK Recomp's check.

Usage: fpslim_check.py [random cases per FPCR value and op, default 100000] [--base <commit> | --base-dir <dir>]

--base-dir takes the base side's runtime headers from a directory instead (a tree without git history).
"""
import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests' / 'diff'))
from common import MSYS_BIN, compiler  # noqa: E402

BASE = '82df3568e5241d6ac04b6eeb887ec4365bd09ae0'
FLAGS = ['-fno-strict-aliasing', '-Wno-unused-function']


def base_headers(ref, dst):
    """Write runtime/*.h of commit ref into dst/runtime and return that directory."""
    out = dst / 'runtime'
    out.mkdir(parents=True, exist_ok=True)
    names = subprocess.check_output(['git', '-C', str(ROOT), 'ls-tree', '--name-only', ref, 'runtime/'], text=True)
    for name in names.split():
        if name.endswith('.h'):
            data = subprocess.check_output(['git', '-C', str(ROOT), 'show', f'{ref}:{name}'])
            (out / Path(name).name).write_bytes(data)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('n', nargs='?', default='100000')
    base = ap.add_mutually_exclusive_group()
    base.add_argument('--base', default=BASE)
    base.add_argument('--base-dir', type=Path, help="the base commit's runtime/*.h, in place of git")
    args = ap.parse_args()
    work = ROOT / 'build' / 'test' / 'fpslim'
    work.mkdir(parents=True, exist_ok=True)
    base_rt = args.base_dir.resolve() if args.base_dir else base_headers(args.base, work / 'base')
    src = str(ROOT / 'tests' / 'fpslim_check.c')
    exe = work / ('fpslim_check.exe' if os.name == 'nt' else 'fpslim_check')
    env = dict(os.environ)
    if os.name == 'nt' and MSYS_BIN.exists():
        env['PATH'] = str(MSYS_BIN) + os.pathsep + env.get('PATH', '')
    sides = [('base_', base_rt), ('cur_', ROOT / 'runtime')]
    # x86-64-v3 (FMA3) and v2 (the FMA emulation of simd_fp.h FN(hfma)); the lifted code's level and the runtime's
    for march, opt in [(m, o) for m in ('x86-64-v3', 'x86-64-v2') for o in ('-O1', '-O2')]:
        objs = []
        for side, inc in sides:
            obj = work / f'{side}side.o'
            subprocess.check_call([compiler(), opt, f'-march={march}', *FLAGS, '-I', str(inc), f'-DFPSLIM_SIDE={side}',
                                   '-c', src, '-o', str(obj)], env=env)
            objs.append(str(obj))
        subprocess.check_call([compiler(), opt, f'-march={march}', *FLAGS, '-I', str(ROOT / 'runtime'), '-DFPSLIM_MAIN',
                               src, *objs, '-o', str(exe), *([] if os.name == 'nt' else ['-lm'])], env=env)
        print(march, opt, end=': ', flush=True)
        if subprocess.run([str(exe), args.n], env=env).returncode:
            return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
