"""runtime/deck_keys.c: when the Steam Deck Desktop Layout tip is due (#571).

tests/deck_keys_check.c includes deck_keys.c with the Deck detection (cfg_on_steam_deck) stubbed. The tip is due on a
Deck that Steam did not start the game on (no SteamGameId, an empty one or "0"), never off a Deck or under Steam, and
only once a run.
Needs clang (MSYS2 UCRT64 on Windows, or XCX_CLANG).
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class DeckKeys(unittest.TestCase):
    exe = None

    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.exe = Path(cls.build.name) / ('deck_keys_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "runtime"}',
                        str(ROOT / 'tests/deck_keys_check.c'), '-o', str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def run_check(self, *args, game_id=None):
        env = {k: v for k, v in os.environ.items() if k.lower() != 'steamgameid'}
        if game_id is not None:
            env['SteamGameId'] = game_id
        r = subprocess.run([str(self.exe), *args], capture_output=True, text=True, env=env, timeout=30)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.strip()

    def test_deck_outside_steam(self):
        self.assertEqual(self.run_check('layout', '1'), 'layout 1')
        self.assertEqual(self.run_check('layout', '1', ''), 'layout 1')
        self.assertEqual(self.run_check('layout', '1', '0'), 'layout 1')

    def test_deck_under_steam(self):
        self.assertEqual(self.run_check('layout', '1', '1234567'), 'layout 0')   # a Steam game
        self.assertEqual(self.run_check('layout', '1', '3000000001'), 'layout 0')   # a non-Steam shortcut

    def test_not_a_deck(self):
        self.assertEqual(self.run_check('layout', '0'), 'layout 0')
        self.assertEqual(self.run_check('layout', '0', '1234567'), 'layout 0')

    def test_tip_once_a_run(self):
        self.assertEqual(self.run_check('take', '1'), 'take 1 0')

    def test_tip_reads_steam_game_id(self):
        self.assertEqual(self.run_check('take', '1', game_id='3000000001'), 'take 0 0')
        self.assertEqual(self.run_check('take', '0'), 'take 0 0')


if __name__ == '__main__':
    unittest.main()
