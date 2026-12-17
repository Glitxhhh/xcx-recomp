"""runtime/tutorials.c through tests/tutorials_check.c: the longer copies of the game's three tip tables (made-up tables
in the game's layout), made again when the game reloads one or a tutorial joins later; the shown and read marks; the
first-time opening and the player's settings; the pictures' files. The game's side is simulated. No game files.

    python tests/tutorials_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                       one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class Tutorials(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'tutorials'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('tutorials_check.exe' if os.name == 'nt' else 'tutorials_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            # -Wno-bitwise-instead-of-logical: Ubuntu's clang warns on runtime/simd_fp.h (macro FOK, through host.h)
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical',
                            '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / 'tutorials_check.c'), '-o', str(exe)],
                           check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=60)
            print(opt, r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
