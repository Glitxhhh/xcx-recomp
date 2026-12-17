"""installer/update.py with fake steps: --apply-update, --stage, --apply-staged and --rollback through cli.main, the
save backups, result.json and progress.txt, the exit codes, waiting for the game and RecompLauncher's refusal. No game
files, no tools; stdlib only.

Run: python tests/installer_update_test.py
"""
import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import cli, ini, runner, state, update  # noqa: E402
from installer.layout import Layout  # noqa: E402

GAME_EXE = 'xcx.exe' if os.name == 'nt' else 'xcx'


class Fake(runner.Step):
    """Stand-ins for the real steps that write what they would, in small: extract romfs/ and exefs/ (needs the game
    files when its key changes, as Check.inputs), lift in the temp folder, compile the exe (its content names the
    release), prepare a seed file, cleanup xcx.ini."""

    def __init__(self, id, transient=False, always=False):
        self.id, self.transient, self.always = id, transient, always

    def key(self, ctx):
        if self.id == 'extract':
            return 'extract:' + FAKE.game
        if self.id == 'lift':
            return f'lift:{ctx.layout.release}:{ctx.keys["extract"]}'
        if self.id in ('compile', 'prepare'):
            return f'{self.id}:{ctx.layout.release}:{ctx.keys["extract"]}'
        return ''

    def current(self, ctx, record):
        if self.id == 'extract':
            return (ctx.dest / 'romfs' / 'romfs.bin').is_file()
        if self.id == 'lift':
            return (ctx.temp / 'gen.out').is_file()
        if self.id == 'compile':
            return (ctx.dest / GAME_EXE).is_file()
        return True

    def run(self, ctx):
        FAKE.ran.append((self.id, ctx.dest.name))
        if self.id == 'check':
            if ctx.will_run('extract') and not getattr(ctx.options, 'base', None):
                raise runner.InstallError('check.inputs_needed')
            return {}
        if FAKE.fail == self.id:
            raise runner.InstallError('compile.failed', code=1, log='x')
        if FAKE.cancel == self.id:
            raise KeyboardInterrupt
        if self.id == 'extract':
            for name in ('romfs', 'exefs'):
                (ctx.dest / name).mkdir(parents=True, exist_ok=True)
            (ctx.dest / 'romfs' / 'romfs.bin').write_text('romfs ' + FAKE.game)
            (ctx.dest / 'exefs' / 'main').write_text('main')
        elif self.id == 'lift':
            ctx.temp.mkdir(parents=True, exist_ok=True)
            (ctx.temp / 'gen.out').write_text('gen')
        elif self.id == 'compile':
            (ctx.dest / GAME_EXE).write_text('exe ' + ctx.layout.release)
            (ctx.dest / 'romfs-index.bin').write_text('index ' + ctx.layout.release)
        elif self.id == 'prepare':
            (ctx.dest / 'seed-programs.bin').write_text('seed ' + ctx.layout.release)
            return {'shaders': ctx.options.prepare_shaders}
        elif self.id == 'cleanup':
            ini.write(ctx.dest, ctx.options.lang if ctx.options.lang != 'auto' else 'en-US')
            (ctx.dest / 'profile').mkdir(exist_ok=True)
        return {}


def fake_steps():
    return [Fake('check', always=True), Fake('extract'), Fake('lift', transient=True), Fake('compile'),
            Fake('prepare'), Fake('cleanup', always=True)]


FAKE = SimpleNamespace(game='g1', ran=[], fail=None, cancel=None)


class Bed(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.base = Path(self._tmp.name)
        self.game = self.base / 'game'
        FAKE.game, FAKE.ran, FAKE.fail, FAKE.cancel = 'g1', [], None, None
        env = mock.patch.dict(os.environ)
        env.start()
        self.addCleanup(env.stop)
        os.environ.pop('RECOMPLAUNCHER', None)
        self.relaunched = []
        for target, value in (('installer.cli.all_steps', fake_steps),
                              ('installer.update.relaunch', lambda dest: self.relaunched.append(Path(dest))),
                              ('installer.steps.game_running', lambda exe: False)):
            p = mock.patch(target, value)
            p.start()
            self.addCleanup(p.stop)
        self.install('0.2.0')
        (self.game / 'profile' / 'save').mkdir(parents=True)
        (self.game / 'profile' / 'save' / 'slot1.sav').write_bytes(b'my save')
        FAKE.ran = []

    def tearDown(self):
        self._tmp.cleanup()

    def layout(self, release):
        return Layout(root=self.base, dev=False, release=release, python=Path('python'), tools=Path('tools'),
                      recomp=Path('recomp'), llvm=Path('llvm'), deps=None, runtime=Path('rt'),
                      runtime_lib=Path('lib'), ninja=Path('ninja'), hactool=Path('hactool'), xlate=Path('xlate'),
                      temp=self.base / 'temp')

    def cli(self, release, *argv):
        out = io.StringIO()
        with mock.patch('installer.cli.layouts.find', lambda root: self.layout(release)), \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            code = cli.main(list(argv))
        self.out = out.getvalue()
        return code

    def install(self, release):
        """A first install with the game files (a fake --base is enough for the fake check)."""
        keys = self.base / 'prod.keys'
        keys.write_text('x')
        self.assertEqual(self.cli(release, '--base', str(keys), '--lang', 'en-US', '--dest', str(self.game)), 0)

    def result(self):
        return json.loads((self.game / 'update' / 'result.json').read_text(encoding='utf-8'))

    def exe(self, folder=None):
        return ((folder or self.game) / GAME_EXE).read_text()

    def backups(self):
        folder = self.game / 'update' / 'save-backups'
        return sorted(p.name for p in folder.iterdir()) if folder.is_dir() else []


class ApplyUpdateTest(Bed):
    def test_update_in_place_keeps_saves_and_writes_result_and_progress(self):
        code = self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch')
        self.assertEqual(code, 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertNotIn(('extract', 'game'), FAKE.ran)   # the game files were not needed
        self.assertEqual((self.game / 'profile' / 'save' / 'slot1.sav').read_bytes(), b'my save')
        r = self.result()
        self.assertEqual((r['ok'], r['action'], r['from'], r['to'], r['error'], r['exit']),
                         (True, 'apply-update', '0.2.0', '0.2.1', '', 0))
        [backup] = self.backups()
        self.assertTrue(backup.startswith('0.2.0-'))
        self.assertEqual((self.game / 'update' / 'save-backups' / backup / 'save' / 'slot1.sav').read_bytes(),
                         b'my save')
        lines = (self.game / 'update' / 'progress.txt').read_text(encoding='utf-8').splitlines()
        self.assertTrue(lines and all(line.startswith(('progress ', 'warning: ', 'error: ')) for line in lines))
        self.assertTrue(lines[-1].startswith('progress 1.000'))
        self.assertTrue(self.out.startswith('{'))   # stdout keeps the JSON events without --progress-lines
        self.assertEqual(self.relaunched, [self.game])
        self.assertEqual(state.load(self.game)['complete'], '0.2.1')

    def test_progress_lines_on_stdout_too(self):
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--progress-lines'), 0)
        self.assertTrue(self.out.startswith('progress 0 '))

    def test_needs_game_files_stops_before_changing_anything(self):
        FAKE.game = 'g2'   # a release that expects other game files: the extraction must run again
        before = {p.name: p.stat().st_mtime_ns for p in self.game.iterdir() if p.is_file() and p.name != state.NAME}
        code = self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch')
        self.assertEqual(code, update.NEEDS_GAME)
        self.assertEqual([s for s, _ in FAKE.ran], ['check'])
        self.assertEqual(self.exe(), 'exe 0.2.0')
        after = {p.name: p.stat().st_mtime_ns for p in self.game.iterdir() if p.is_file() and p.name != state.NAME}
        self.assertEqual(before, after)
        self.assertEqual(state.load(self.game)['complete'], '0.2.0')
        r = self.result()
        self.assertEqual((r['ok'], r['error'], r['intact'], r['exit']), (False, 'check.inputs_needed', True, 3))
        self.assertEqual(self.relaunched, [self.game])   # the old build is intact: back to the game

    def test_build_failure_is_4_and_relaunches_the_intact_build(self):
        FAKE.fail = 'compile'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch'), update.FAILED)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual((self.result()['error'], self.result()['intact']), ('compile.failed', True))
        self.assertEqual(self.relaunched, [self.game])

    def test_failure_after_the_new_exe_is_not_intact(self):
        FAKE.fail = 'prepare'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch'), update.FAILED)
        self.assertFalse(self.result()['intact'])
        self.assertEqual(self.relaunched, [])

    def test_cancel_is_5(self):
        FAKE.cancel = 'compile'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), update.CANCELLED)
        self.assertEqual(self.result()['error'], 'update.cancelled')

    def test_refused_under_recomplauncher(self):
        os.environ['RECOMPLAUNCHER'] = '1'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch'), update.REFUSED)
        self.assertEqual(FAKE.ran, [])
        self.assertEqual(self.backups(), [])
        self.assertFalse((self.game / 'update').exists())   # nothing written under the launcher
        self.assertEqual(self.relaunched, [])

    def test_refused_while_the_game_runs(self):
        with mock.patch('installer.steps.game_running', lambda exe: True), \
                mock.patch.object(update, 'WAIT_SECONDS', 0.2):
            self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), update.REFUSED)
        self.assertEqual(FAKE.ran, [])
        self.assertEqual(self.result()['error'], 'update.game_running')

    def test_not_an_install(self):
        empty = self.base / 'empty'
        empty.mkdir()
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(empty)), update.NEEDS_GAME)
        self.assertEqual(json.loads((empty / 'update' / 'result.json').read_text())['error'], 'update.not_installed')

    def test_keeps_the_recorded_build_options(self):
        st = state.load(self.game)
        st['steps']['dlss'] = {'key': 'k', 'installed': '310.4.0'}
        st['steps']['prepare']['shaders'] = 'off'
        state.save(self.game, st)
        args = SimpleNamespace(dlss=False, fsr4=False)
        update.options(args, st)
        self.assertEqual((args.dlss, args.fsr4, args.prepare_shaders, args.lang, args.base), (True, False, 'off',
                                                                                             'auto', None))

    def test_bad_combinations_are_usage_errors(self):
        for argv in (('--apply-update', '--rollback'), ('--wait-pid', '5'), ('--apply-update', '--keys', 'k'),
                     ('--apply-update', '--play')):
            with self.assertRaises(SystemExit) as e:
                self.cli('0.2.1', *argv, '--dest', str(self.game))
            self.assertEqual(e.exception.code, 2, argv)
        self.assertEqual(FAKE.ran, [])


class BackupTest(Bed):
    def test_keeps_the_newest_three(self):
        for _ in range(5):
            update.backup_profile(self.game, '0.2.0+abc')
        names = self.backups()
        self.assertEqual(len(names), 3)
        self.assertEqual(names, sorted(names, key=lambda n: int(n.rsplit('-', 1)[1]) if n.count('-') > 1 else 1))
        self.assertTrue(all(n.startswith('0.2.0+abc-') for n in names))

    def test_no_profile_no_backup(self):
        other = self.base / 'other'
        other.mkdir()
        self.assertIsNone(update.backup_profile(other, '0.2.0'))


class WaitTest(unittest.TestCase):
    def test_wait_pid(self):
        quick = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(0.5)'])
        self.assertTrue(update.wait_pid(quick.pid, 20))
        quick.wait()
        slow = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])
        try:
            t0 = time.monotonic()
            self.assertFalse(update.wait_pid(slow.pid, 0.5))
            self.assertLess(time.monotonic() - t0, 5)
        finally:
            slow.kill()
            slow.wait()

    def test_a_pid_that_is_gone(self):
        p = subprocess.Popen([sys.executable, '-c', 'pass'])
        p.wait()
        self.assertTrue(update.wait_pid(p.pid, 1))


class StageTest(Bed):
    def stage(self, release='0.2.1'):
        return self.cli(release, '--stage', str(self.game / 'update' / 'staged'), '--dest', str(self.game))

    def test_stage_changes_nothing_in_the_install(self):
        before = {p.relative_to(self.game).as_posix(): p.stat().st_mtime_ns for p in self.game.rglob('*')
                  if p.is_file()}
        self.assertEqual(self.stage(), 0)
        staged = self.game / 'update' / 'staged'
        after = {p.relative_to(self.game).as_posix(): p.stat().st_mtime_ns for p in self.game.rglob('*')
                 if p.is_file() and not p.relative_to(self.game).as_posix().startswith('update/')}
        self.assertEqual(after, before)
        self.assertEqual(self.exe(staged), 'exe 0.2.1')
        self.assertEqual(self.exe(), 'exe 0.2.0')
        for name in ('romfs', 'exefs', 'profile'):   # linked, not copied
            self.assertTrue(update.is_link(staged / name), name)
            self.assertEqual(os.path.realpath(staged / name), os.path.realpath(self.game / name))
        self.assertNotIn('extract', [s for s, _ in FAKE.ran])
        self.assertEqual(update.read_json(staged / update.STAGE_MARK)['staged'], '0.2.1')
        self.assertEqual(state.load(staged)['complete'], '0.2.1')
        self.assertEqual(state.load(staged)['steps']['prepare']['shaders'], 'background')   # the game may run
        self.assertEqual(self.backups(), [])
        self.assertTrue(self.result()['ok'])

    def test_stage_refuses_a_folder_that_is_not_empty(self):
        other = self.base / 'game' / 'update' / 'staged'
        other.mkdir(parents=True)
        (other / 'mine.txt').write_text('x')
        self.assertEqual(self.stage(), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.stage_not_empty')
        self.assertEqual(self.cli('0.2.1', '--stage', str(self.game / 'romfs' / 'x'), '--dest', str(self.game)),
                         update.FAILED)

    def test_stage_needs_game_files_is_3(self):
        FAKE.game = 'g2'
        self.assertEqual(self.stage(), update.NEEDS_GAME)
        self.assertEqual(self.exe(), 'exe 0.2.0')

    def test_apply_staged_then_rollback_twice(self):
        self.assertEqual(self.stage(), 0)
        staged = self.game / 'update' / 'staged'
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game), '--relaunch'), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual((self.game / 'seed-programs.bin').read_text(), 'seed 0.2.1')
        self.assertEqual(state.load(self.game)['complete'], '0.2.1')
        self.assertFalse(staged.exists())
        # the links went, never what they pointed at
        self.assertEqual((self.game / 'romfs' / 'romfs.bin').read_text(), 'romfs g1')
        self.assertEqual((self.game / 'profile' / 'save' / 'slot1.sav').read_bytes(), b'my save')
        previous = self.game / 'update' / 'previous'
        self.assertEqual(self.exe(previous), 'exe 0.2.0')
        manifest = update.read_json(previous / update.MANIFEST)
        self.assertEqual((manifest['release'], manifest['replaced_by']), ('0.2.0', '0.2.1'))
        self.assertEqual(manifest['names'][-1], state.NAME)
        self.assertTrue(set(manifest['names']).isdisjoint(update.LINKED))
        self.assertNotIn('xcx.ini', manifest['names'])
        r = self.result()
        self.assertEqual((r['action'], r['from'], r['to'], r['ok']), ('apply-staged', '0.2.0', '0.2.1', True))
        self.assertEqual(len(self.backups()), 1)
        self.assertEqual(self.relaunched, [self.game])

        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual(state.load(self.game)['complete'], '0.2.0')
        self.assertEqual(self.exe(previous), 'exe 0.2.1')
        self.assertEqual((self.result()['from'], self.result()['to']), ('0.2.1', '0.2.0'))
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual((self.game / 'profile' / 'save' / 'slot1.sav').read_bytes(), b'my save')
        self.assertEqual(len(self.backups()), 3)

    def test_apply_staged_refuses_an_unfinished_or_stale_stage(self):
        staged = self.game / 'update' / 'staged'
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.stage_not_staged')
        self.assertEqual(self.stage(), 0)
        st = state.load(self.game)
        st['steps']['extract']['key'] = 'extract:other'   # the install's game files changed since
        state.save(self.game, st)
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.stage_stale')
        self.assertEqual(self.exe(), 'exe 0.2.0')

    def test_a_failed_swap_puts_everything_back(self):
        self.assertEqual(self.stage(), 0)
        staged = self.game / 'update' / 'staged'
        real = os.replace
        calls = []

        def flaky(src, dst):
            calls.append(src)
            if len(calls) == 4:
                raise PermissionError('held')
            return real(src, dst)

        with mock.patch('installer.update.os.replace', flaky):
            self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game),
                                      '--relaunch'), update.FAILED)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual(self.exe(staged), 'exe 0.2.1')
        self.assertEqual(state.load(self.game)['complete'], '0.2.0')
        r = self.result()
        self.assertEqual((r['error'], r['intact']), ('update.swap_failed', True))
        self.assertFalse((self.game / 'update' / 'previous').exists())
        self.assertEqual(self.relaunched, [self.game])

    def test_rollback_without_previous(self):
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.no_previous')

    def test_apply_update_drops_an_older_previous(self):
        self.assertEqual(self.stage(), 0)
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(self.game / 'update' / 'staged'), '--dest',
                                  str(self.game)), 0)
        self.assertEqual(self.cli('0.2.2', '--apply-update', '--dest', str(self.game)), 0)
        self.assertFalse((self.game / 'update' / 'previous').exists())

    def test_remove_tree_leaves_link_targets_alone(self):
        target = self.base / 'target'
        target.mkdir()
        (target / 'keep.txt').write_text('keep')
        tree = self.base / 'tree' / 'deep'
        tree.mkdir(parents=True)
        update.make_link(target, tree / 'link')
        update.remove_tree(self.base / 'tree')
        self.assertFalse((self.base / 'tree').exists())
        self.assertEqual((target / 'keep.txt').read_text(), 'keep')


if __name__ == '__main__':
    unittest.main()
