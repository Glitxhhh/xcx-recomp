"""Built-in mods (docs/builtin-mods.md).

- runtime/builtin_mods.c through tests/builtin_mods_check.c, on a made-up file list: a first install (default off and
  default on), a part turned off by the player staying off, hand-edited and extra files put back as built, a deleted
  folder restored, a part the build no longer ships turned off and deleted, XCX_BUILTIN_MODS=0.
- tools/gen_builtin_mods.py: runtime/builtin_mods_files.inc is current, and every built-in mod in
  tools/data/builtin-mods/ says builtin = 1, default = on|off, a name and a description in English, Russian and
  Simplified Chinese (the menu languages).
- installer/mods.py: a built-in is listed with its own description and can't be removed.
Needs clang for the first part (MSYS2 UCRT64, or the llvm folder of XCX Setup on PATH).
"""
import configparser
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools'))
from installer import mods  # noqa: E402
import gen_builtin_mods  # noqa: E402


def clang():
    env = os.environ.get('XCX_CLANG', '')   # a path, or a name on PATH (CI's Linux job says "clang")
    found = (shutil.which(env) if env else None) or env or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def fixture(files):
    """The C list builtin_mods.c includes, for files = [(mod, path, bytes)]."""
    out = []
    for i, (_, _, data) in enumerate(files):
        out.append(f'static const unsigned char builtin_file_{i}[] = {{{", ".join(str(b) for b in data) or ""}{", " if data else ""}0}};')
    out.append('static const BuiltinFile builtin_files[] = {')
    for i, (mod, path, _) in enumerate(files):
        out.append(f'    {{"{mod}", "{path}", builtin_file_{i}, sizeof builtin_file_{i} - 1}},')
    out += ['    {0, 0, 0, 0}', '};', f'#define BUILTIN_COUNT {len(files)}', '']
    return '\n'.join(out)


ON_INI = b'name = Test on\nbuiltin = 1\ndefault = on\n'
OFF_INI = b'name = Test off\nbuiltin = 1\ndefault = off\n'
BUILD_A = [('t.on', 'mod.json', b'{"id": "t.on"}'), ('t.on', 'library.ini', ON_INI),
           ('t.on', 'romfs/bdat/a.json', b'{"patch": true}'),
           ('t.off', 'mod.json', b'{"id": "t.off"}'), ('t.off', 'library.ini', OFF_INI),
           ('t.off', 'romfs/x/y.xpatch', b'XPAT\x01'), ('t.off', 'romfs/empty.txt', b'')]
BUILD_B = [f for f in BUILD_A if f[0] == 't.off']   # a later build that no longer ships t.on


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX Setup\'s llvm folder on PATH)')
class Installer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.exes = {name: cls.compile(name, files) for name, files in (('a', BUILD_A), ('b', BUILD_B))}

    @classmethod
    def compile(cls, name, files):
        d = Path(cls.build.name)
        inc = d / f'files_{name}.inc'
        inc.write_text(fixture(files), encoding='utf-8', newline='\n')
        exe = d / (f'builtin_mods_check_{name}' + ('.exe' if os.name == 'nt' else ''))
        rt = ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        stub = []
        if os.name != 'nt':   # platform/linux.c's clipboard calls SDL, which these tests don't need (as cheats_state_test)
            sdl = d / 'sdl'
            (sdl / 'SDL3').mkdir(parents=True, exist_ok=True)
            (sdl / 'SDL3' / 'SDL_clipboard.h').write_text(
                '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
            (sdl / 'sdl_stub.c').write_text(
                '#include <SDL3/SDL_clipboard.h>\nbool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
        subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration', f'-I{rt}',
                        f'-I{rt / "platform"}', f'-DBUILTIN_MODS_FILES="{inc.as_posix()}"', *stub,
                        str(ROOT / 'tests/builtin_mods_check.c'), str(rt / f'platform/{plat}.c'),
                        str(rt / 'platform/common.c'), *libs, '-o', str(exe)], check=True)
        return exe

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.mods = Path(self.tmp.name) / 'mods'

    def tearDown(self):
        self.tmp.cleanup()

    def run_build(self, name='a', env=None):
        r = subprocess.run([str(self.exes[name]), str(self.mods)], capture_output=True, text=True, timeout=60,
                           env=dict(os.environ, **(env or {})))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.splitlines()

    def enabled(self):
        p = self.mods / 'romfs-enabled.txt'
        return p.read_text(encoding='utf-8').split() if p.exists() else []

    def test_first_install(self):
        out = self.run_build()
        for mod, path, data in BUILD_A:
            self.assertEqual((self.mods / mod / path).read_bytes(), data, path)
        self.assertEqual(self.enabled(), ['t.on'])   # default on goes on; default off stays off
        self.assertIn('set t.on 1', out)
        self.assertEqual((self.mods / 'builtin-mods.txt').read_text(encoding='utf-8').split('\n')[1:3],
                         ['t.on', 't.off'])

    def test_choice_kept(self):
        self.run_build()
        (self.mods / 'romfs-enabled.txt').write_text('t.off\n', encoding='utf-8')   # the player swapped them
        out = self.run_build()
        self.assertEqual(self.enabled(), ['t.off'])
        self.assertFalse([line for line in out if line.startswith('set ')], out)

    def test_files_put_back(self):
        self.run_build()
        (self.mods / 't.on/romfs/bdat/a.json').write_bytes(b'{"patch": false}')   # hand-edited
        (self.mods / 't.on/romfs/bdat/extra.json').write_bytes(b'{}')             # added by hand
        (self.mods / 't.off/romfs/x/y.xpatch').unlink()                           # lost
        out = self.run_build()
        self.assertEqual((self.mods / 't.on/romfs/bdat/a.json').read_bytes(), b'{"patch": true}')
        self.assertFalse((self.mods / 't.on/romfs/bdat/extra.json').exists())
        self.assertEqual((self.mods / 't.off/romfs/x/y.xpatch').read_bytes(), b'XPAT\x01')
        self.assertEqual(out.count('reload'), 2)
        quiet = self.run_build()   # nothing to do: nothing written, nothing logged
        self.assertEqual(quiet, [])

    def test_deleted_folder_restored(self):
        self.run_build()
        shutil.rmtree(self.mods / 't.on')
        self.run_build()
        self.assertEqual((self.mods / 't.on/mod.json').read_bytes(), b'{"id": "t.on"}')
        self.assertEqual(self.enabled(), ['t.on'])

    def test_no_longer_shipped(self):
        self.run_build('a')
        out = self.run_build('b')
        self.assertFalse((self.mods / 't.on').exists())
        self.assertIn('set t.on 0', out)
        self.assertEqual(self.enabled(), [])
        self.assertTrue((self.mods / 't.off/mod.json').exists())

    def test_switched_off(self):
        self.assertEqual(self.run_build(env={'XCX_BUILTIN_MODS': '0'}), [])
        self.assertFalse(self.mods.exists())


class Sources(unittest.TestCase):
    def test_inc_current(self):
        r = subprocess.run([sys.executable, str(ROOT / 'tools/gen_builtin_mods.py'), '--check'], capture_output=True,
                           text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_every_builtin_described(self):
        for d in sorted(p for p in gen_builtin_mods.SOURCES.glob('*') if p.is_dir()):
            with self.subTest(mod=d.name):
                ini = configparser.ConfigParser(interpolation=None)
                ini.read_string('[m]\n' + (d / 'library.ini').read_text(encoding='utf-8'))
                m = ini['m']
                self.assertEqual(m.get('builtin'), '1')
                self.assertIn(m.get('default'), ('on', 'off'))
                for key in ('name', 'description', 'description.ru', 'description.zh-Hans'):
                    self.assertTrue(m.get(key, '').strip(), f'library.ini has no {key}')
                # The Mods tab's fields (runtime/mod_library.h ModLibRow): a longer text is not shown at all.
                for key, cap in (('description', 400), ('description.ru', 800), ('description.zh-Hans', 800)):
                    self.assertLess(len(m[key].encode('utf-8')), cap, f'{key} is too long for the Mods tab')
                self.assertEqual(json.loads((d / 'mod.json').read_text(encoding='utf-8')).get('id'), d.name)


class Setup(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dest = Path(self.tmp.name)
        part = self.dest / 'mods' / 'classic.test'
        (part / 'romfs').mkdir(parents=True)
        (part / 'library.ini').write_text('name = Classic: Test\nbuiltin = 1\ndescription = What it does.\n'
                                          'description.ru = Что он делает.\n', encoding='utf-8')
        hand = self.dest / 'mods' / 'by.hand'
        (hand / 'romfs').mkdir(parents=True)

    def tearDown(self):
        self.tmp.cleanup()

    def test_listed_with_its_description(self):
        rows = {r['id']: r for r in mods.installed(self.dest)}
        self.assertTrue(rows['classic.test']['builtin'])
        self.assertEqual(rows['classic.test']['descriptions'], {'en': 'What it does.', 'ru': 'Что он делает.'})
        self.assertFalse(rows['by.hand']['builtin'])
        self.assertTrue(mods.is_builtin(self.dest, 'classic.test'))
        self.assertFalse(mods.is_builtin(self.dest, 'by.hand'))

    def test_not_removed(self):
        with self.assertRaises(mods.ModError) as e:
            mods.remove(self.dest, 'classic.test')
        self.assertEqual(e.exception.id, 'mods.builtin')
        self.assertTrue((self.dest / 'mods' / 'classic.test').is_dir())
        mods.remove(self.dest, 'by.hand')
        self.assertFalse((self.dest / 'mods' / 'by.hand').exists())


if __name__ == '__main__':
    unittest.main()
