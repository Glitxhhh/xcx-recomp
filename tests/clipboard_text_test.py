"""runtime/clipboard_text_sdl.c through tests/clipboard_text_check.c: the clipboard text of the menu's own text entry is cut
at the size and after a whole character, the returned string stays valid until the next call, an empty or unreadable
clipboard gives "", and a set reaches the platform. A fake platform; no game files, no SDL.

    python tests/clipboard_text_test.py       (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                                one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class ClipboardText(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'clipboard_text'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('clipboard_text_check.exe' if os.name == 'nt' else 'clipboard_text_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-c23-extensions',
                            '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / 'clipboard_text_check.c'),
                            '-o', str(exe)], check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            print(opt, r.stdout.splitlines()[-1])

    def test_plat_clipboard_get_stays_off_windows(self):
        """plat_clipboard_get is gfx_window_sdl.c's only; tools/build_game.py leaves *_sdl.* out of a Windows build, so a
        runtime file that uses it must be one (clipboard_text.c once was not, and the Windows runtime did not link)."""
        for src in sorted((ROOT / 'runtime').glob('*.c')):
            if 'plat_clipboard_get' in src.read_text(encoding='utf-8', errors='replace'):
                self.assertTrue(src.stem.endswith('_sdl'), f'{src.name} uses plat_clipboard_get but is built on Windows')


if __name__ == '__main__':
    unittest.main()
