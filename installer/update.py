"""Updating from the game (issue #627, docs/installer.md "Updating from the game"): what a newer Setup does when the
game downloaded it and quit. The game unpacks the new release into <game>/update/setup-<version>/ and runs its CLI
against the install folder, so where the player's own Setup lives does not matter.

    --apply-update --dest GAME [--wait-pid PID] [--relaunch] [--progress-lines]
        Update mode in place (runner.py): waits for the game to end, backs up profile/, runs the steps with no game
        files (the extraction's record is enough while the expected hashes stay the same) and, when they are needed,
        stops in the check step before any step changes the folder.
    --stage DIR --dest GAME [--progress-lines]
        Builds this release into DIR while the game may still run: at the lowest priority, against the installed
        romfs/, exefs/, aoc/, mods/ and profile/ through links (never a copy; the build bakes their real paths into the
        exe), and with nothing in GAME changed. DIR must be on GAME's disk; GAME/update/staged is the usual place. A
        staging run that stopped resumes where it stopped, as any Setup run does.
    --apply-staged DIR --dest GAME [--wait-pid PID] [--relaunch]
        Swaps the staged build in by renames (seconds): each top-level entry the staged build made replaces GAME's,
        whose old one goes to GAME/update/previous/ (one build back; manifest.json lists the names).
    --rollback --dest GAME [--wait-pid PID] [--relaunch]
        Swaps GAME/update/previous/ back in the same way; the build it replaces becomes previous/, so a second
        rollback undoes the first.

Every action refuses under RecompLauncher (RECOMPLAUNCHER set: the launcher updates its games itself; exit 2, nothing
written). Otherwise each writes GAME/update/result.json: {"ok", "action", "from", "to", "error" (a message id of installer/text/en.json, or ""),
"intact" (the build that was there is still in place), "exit"}. Builds also write the launcher's progress lines
(events.py) to GAME/update/progress.txt. --apply-update, --apply-staged and --rollback back up profile/ first to
GAME/update/save-backups/<old version>-<UTC stamp>/ and keep the newest three.

Exit codes: 0 done, 2 refused (RecompLauncher, the game still running), 3 needs the game files (run Setup by hand),
4 failed (the build that was there is intact unless result.json says otherwise), 5 cancelled.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

from . import ini
from . import play as plays
from . import state as statefile
from .events import GAME_EXE
from .runner import now_utc
from .shaders import CHOICES

OK, REFUSED, NEEDS_GAME, FAILED, CANCELLED = 0, 2, 3, 4, 5
FOLDER = 'update'              # GAME/update: the game's downloads and state (runtime) and everything below
BACKUPS = 'save-backups'
KEEP_BACKUPS = 3
PREVIOUS = 'previous'
MANIFEST = 'manifest.json'
STAGE_MARK = 'xcx-stage.json'  # in a staging folder: which install it builds for and, once done, the release
WAIT_SECONDS = 60
# The install's inputs a staged build reads in place; never copied, never swapped
LINKED = ('romfs', 'exefs', 'aoc', 'mods', 'profile')
# Staging folder entries that are not the build: they stay in GAME as they are
NOT_SWAPPED = {'xcx.ini', STAGE_MARK, '.setup-temp', 'logs', FOLDER, statefile.NAME, *LINKED}
NEEDS_GAME_IDS = {'check.inputs_needed', 'check.input_missing'}


def main(args, layout, dest, steps=None):
    """The action args name; its exit code. steps: the steps a build runs (tests), else all of them."""
    if args.apply_update:
        return Action('apply-update', layout, dest).run(lambda a: a.apply_update(args, steps), args)
    if args.stage:
        return Action('stage', layout, dest).run(lambda a: a.stage(args, steps), args)
    if args.apply_staged:
        return Action('apply-staged', layout, dest).run(lambda a: a.apply_staged(args), args)
    return Action('rollback', layout, dest).run(lambda a: a.rollback(args), args)


class Stop(Exception):
    """Ends an action with an exit code and a message id; intact: the build that was there is still in place."""

    def __init__(self, code, id='', intact=True, **params):
        super().__init__(id)
        self.code, self.id, self.intact, self.params = code, id, intact, params


class Action:
    def __init__(self, name, layout, dest):
        self.name, self.layout, self.dest = name, layout, Path(dest)
        self.folder = self.dest / FOLDER
        self.release_from = self.release_to = ''

    def run(self, body, args):
        intact, error, params = True, '', {}
        try:
            if launcher():
                raise Stop(REFUSED, 'update.launcher')
            self.folder.mkdir(parents=True, exist_ok=True)
            body(self)
            code = OK
        except Stop as e:
            code, error, intact, params = e.code, e.id, e.intact, e.params
        except KeyboardInterrupt:
            code, error = CANCELLED, 'update.cancelled'
        if error:
            say(f'{self.name}: {error} {params}' if params else f'{self.name}: {error}')
        if error != 'update.launcher':   # under the launcher nothing is written: the exit code says it
            self.result(code, error, intact)
        if getattr(args, 'relaunch', False) and (code == OK or intact) and error != 'update.launcher':
            relaunch(self.dest)
        return code

    def result(self, code, error, intact):
        data = {'ok': code == OK, 'action': self.name, 'from': self.release_from, 'to': self.release_to,
                'error': error, 'intact': intact, 'exit': code, 'finished': now_utc()}
        try:
            write_json(self.folder / 'result.json', data)
        except OSError as e:   # the folder is not writable: the exit code still tells
            say(f'cannot write {self.folder / "result.json"}: {e}')

    # ---- the actions

    def apply_update(self, args, steps):
        state = self.installed()
        self.release_to = self.layout.release
        self.wait_for_game(args.wait_pid)
        before = exe_identity(self.dest)
        self.backup()
        options(args, state)
        result, rep = self.build(args, self.dest, steps)
        if result == 'ok':
            remove_tree(self.folder / PREVIOUS)   # a build kept by an earlier swap is no longer one back
            return
        raise Stop(build_exit(result, rep), build_error(result, rep), intact=exe_identity(self.dest) == before)

    def stage(self, args, steps):
        state = self.installed()
        self.release_to = self.layout.release
        where = Path(args.stage).absolute()
        if is_inside(self.dest, where) or any(is_inside(where, self.dest / n) for n in LINKED):
            raise Stop(FAILED, 'update.stage_not_empty', path=str(where))
        where.mkdir(parents=True, exist_ok=True)
        if not same_disk(where, self.dest):
            raise Stop(FAILED, 'update.stage_other_disk', path=str(where))
        mark = read_json(where / STAGE_MARK)
        if mark is None:
            if any(where.iterdir()):
                raise Stop(FAILED, 'update.stage_not_empty', path=str(where))
            self.prepare_stage(where, state)
        elif not same_path(mark.get('dest', ''), self.dest):
            raise Stop(FAILED, 'update.stage_not_empty', path=str(where))
        else:
            mark.pop('staged', None)   # built again (another release, or a resume)
            write_json(where / STAGE_MARK, mark)
        lower_priority()
        options(args, statefile.load(where))
        if args.prepare_shaders == 'now':
            # the game may be running: its shaders are prepared at its next start instead (Prepare, "background")
            args.prepare_shaders = 'background'
        # A shader_cache path in xcx.ini could point outside the staging folder: the staged build prepares into its own
        result, rep = self.build(args, where, steps, env={'XCX_SHADER_CACHE': ''})
        if result != 'ok':
            raise Stop(build_exit(result, rep), build_error(result, rep))
        mark = read_json(where / STAGE_MARK) or {}
        mark.update(staged=self.layout.release, finished=now_utc())
        write_json(where / STAGE_MARK, mark)

    def prepare_stage(self, where, state):
        """A new staging folder: links to the inputs, the install's record and xcx.ini, and the downloaded libraries
        (so Dlss and Ffx find them in place instead of fetching them again)."""
        from .steps import DLSS_DLL, FFX_PINS
        write_json(where / STAGE_MARK, {'dest': str(self.dest), 'from': state.get('release', '')})
        (self.dest / 'profile').mkdir(exist_ok=True)   # the build bakes its real path into the exe
        for name in LINKED:
            if (self.dest / name).is_dir():
                make_link(self.dest / name, where / name)
        staged = dict(state)
        staged.pop('complete', None)
        statefile.save(where, staged)
        names = [DLSS_DLL, *FFX_PINS, 'amd_fidelityfx_upscaler_vk.so', 'xcx.ini']
        for name in names:
            if (self.dest / name).is_file():
                shutil.copy2(self.dest / name, where / name)
        if (self.dest / 'licenses').is_dir():
            shutil.copytree(self.dest / 'licenses', where / 'licenses')

    def apply_staged(self, args):
        state = self.installed()
        where = Path(args.apply_staged).absolute()
        mark = read_json(where / STAGE_MARK)
        try:
            staged = statefile.load(where) if mark else None
        except statefile.StateError:
            staged = None
        if not mark or not same_path(mark.get('dest', ''), self.dest) or not mark.get('staged') \
                or not staged or staged.get('complete') != mark['staged']:
            raise Stop(FAILED, 'update.stage_not_staged', path=str(where))
        self.release_to = mark['staged']
        for step in ('extract', 'dlc'):   # the staged build read the game files the install holds now
            if (staged['steps'].get(step) or {}).get('key') != (state['steps'].get(step) or {}).get('key'):
                raise Stop(FAILED, 'update.stage_stale')
        if not same_disk(where, self.dest):
            raise Stop(FAILED, 'update.stage_other_disk', path=str(where))
        self.wait_for_game(args.wait_pid)
        self.backup()
        names = sorted(p.name for p in where.iterdir() if not is_link(p) and p.name not in NOT_SWAPPED
                       and not p.name.startswith('update-merge-'))
        names.append(statefile.NAME)   # last: the folder's record names the build it holds
        self.swap(names, where, {'release': state.get('release', ''), 'replaced_by': mark['staged']})
        try:
            ini.write(self.dest, staged.get('lang') or state.get('lang') or 'en-US', self.layout.ini_example)
        except OSError as e:
            say(f'xcx.ini not updated: {e}')
        remove_stage(where)

    def rollback(self, args):
        self.installed()
        previous = self.folder / PREVIOUS
        manifest = read_json(previous / MANIFEST)
        if not manifest or not isinstance(manifest.get('names'), list) \
                or not (previous / statefile.NAME).is_file():
            raise Stop(FAILED, 'update.no_previous')
        self.release_to = manifest.get('release', '')
        self.wait_for_game(args.wait_pid)
        self.backup()
        self.swap(manifest['names'], previous,
                  {'release': manifest.get('replaced_by', ''), 'replaced_by': manifest.get('release', '')})

    # ---- helpers

    def installed(self):
        """The install folder's record; Stop when there is none to update."""
        try:
            state = statefile.load(self.dest)
        except statefile.StateError as e:
            raise Stop(NEEDS_GAME, e.id, path=str(e.path)) from None
        if state is None:
            raise Stop(NEEDS_GAME, 'update.not_installed', path=str(self.dest))
        self.release_from = state.get('release', '')
        return state

    def wait_for_game(self, pid):
        """Wait for the game process (--wait-pid), then for the folder's game to be closed; Stop after WAIT_SECONDS."""
        from .steps import game_running
        end = time.monotonic() + WAIT_SECONDS
        if pid and not wait_pid(pid, WAIT_SECONDS):
            raise Stop(REFUSED, 'update.game_running')
        while game_running(self.dest / GAME_EXE):   # Windows releases the exe a moment after the process ends
            if time.monotonic() >= end:
                raise Stop(REFUSED, 'update.game_running')
            time.sleep(0.5)

    def backup(self):
        try:
            return backup_profile(self.dest, self.release_from)
        except OSError as e:
            raise Stop(FAILED, 'update.backup_failed', path=str(self.dest / 'profile'), detail=str(e)) from None

    def build(self, args, where, steps, env=None):
        from . import cli
        args.dest = where
        with open(self.folder / 'progress.txt', 'w', encoding='utf-8', newline='\n') as progress:
            return cli.build(args, self.layout, where, also=progress, env=env, steps=steps)

    def swap(self, names, source, manifest):
        """Each name: GAME's entry goes to a new previous folder, source's comes into GAME; all renames. A failure
        undoes the renames done so far. Then the new previous folder replaces the old one."""
        part = self.folder / (PREVIOUS + '.part')
        remove_tree(part)
        part.mkdir(parents=True)
        done = []
        try:
            for name in names:
                if exists(self.dest / name):
                    os.replace(self.dest / name, part / name)
                    done.append((self.dest / name, part / name))
                if exists(source / name):
                    os.replace(source / name, self.dest / name)
                    done.append((source / name, self.dest / name))
        except OSError as e:
            for src, dst in reversed(done):
                try:
                    os.replace(dst, src)
                except OSError as undo:
                    say(f'cannot move {dst} back to {src}: {undo}')
                    raise Stop(FAILED, 'update.swap_failed', intact=False, detail=str(e)) from None
            remove_tree(part)
            raise Stop(FAILED, 'update.swap_failed', detail=str(e)) from None
        write_json(part / MANIFEST, {'names': names, **manifest, 'swapped': now_utc()})
        previous = self.folder / PREVIOUS
        old = self.folder / (PREVIOUS + '.old')
        remove_tree(old)
        if exists(previous):
            os.replace(previous, old)
        os.replace(part, previous)
        remove_tree(old)


def say(text):
    print(text, file=sys.stderr, flush=True)


def launcher():
    """RecompLauncher's rule: nothing it installs updates itself."""
    return bool(os.environ.get('RECOMPLAUNCHER'))


def options(args, state):
    """The build options of the folder's last run (an update keeps what the player chose in the window), plus any
    the command line adds. Never game files."""
    steps = (state or {}).get('steps', {})
    ran = ('installed', 'skipped', 'failed', 'kept')   # fields a run with the option on records (Dlss, Ffx)
    args.dlss = bool(getattr(args, 'dlss', False) or any(k in (steps.get('dlss') or {}) for k in ran))
    args.fsr4 = bool(getattr(args, 'fsr4', False) or any(k in (steps.get('ffx') or {}) for k in ran))
    shaders = (steps.get('prepare') or {}).get('shaders')
    args.prepare_shaders = shaders if shaders in CHOICES else 'now'
    args.lang = 'auto'
    args.game = args.base = args.update = args.keys = args.dlss_file = None
    args.dlc = None


def build_exit(result, rep):
    if result == 'cancelled':
        return CANCELLED
    if any(i in NEEDS_GAME_IDS for i in rep.error_ids):
        return NEEDS_GAME
    if 'compile.exe_in_use' in rep.error_ids:
        return REFUSED
    return FAILED


def build_error(result, rep):
    if result == 'cancelled':
        return 'update.cancelled'
    return rep.error_ids[0] if rep.error_ids else 'internal'


def exe_identity(dest):
    try:
        st = (Path(dest) / GAME_EXE).stat()
    except OSError:
        return None
    return st.st_size, st.st_mtime_ns


STAMP = re.compile(r'(\d{8}T\d{6}Z)(?:-(\d+))?$')


def backup_profile(dest, version):
    """Copy dest/profile to dest/update/save-backups/<version>-<UTC stamp>/ (through a .part name) and keep the newest
    KEEP_BACKUPS. Returns the backup's path, or None without a profile."""
    src = Path(dest) / 'profile'
    if not src.is_dir():
        return None
    root = Path(dest) / FOLDER / BACKUPS
    root.mkdir(parents=True, exist_ok=True)
    for stale in root.glob('*.part'):
        remove_tree(stale)
    base = f'{re.sub(r"[^0-9A-Za-z._+-]", "_", version or "") or "unknown"}-{time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())}'
    name, n = base, 1
    while exists(root / name):
        n += 1
        name = f'{base}-{n}'
    part = root / (name + '.part')
    shutil.copytree(src, part)
    os.replace(part, root / name)

    def order(p):
        m = STAMP.search(p.name)
        return (m.group(1), int(m.group(2) or 1)) if m else ('', 0)

    kept = sorted((p for p in root.iterdir() if p.is_dir() and STAMP.search(p.name)), key=order)
    for old in kept[:-KEEP_BACKUPS]:
        remove_tree(old)
    return root / name


def wait_pid(pid, seconds):
    """True once process pid has ended (or never was), False after seconds."""
    if os.name == 'nt':
        import ctypes
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.OpenProcess.restype = ctypes.c_void_p
        handle = kernel.OpenProcess(0x00100000, False, int(pid))   # SYNCHRONIZE
        if not handle:   # gone (or not ours to wait for)
            return True
        try:
            return kernel.WaitForSingleObject(ctypes.c_void_p(handle), int(seconds * 1000)) == 0
        finally:
            kernel.CloseHandle(ctypes.c_void_p(handle))
    end = time.monotonic() + seconds
    while pid_alive(pid):
        if time.monotonic() >= end:
            return False
        time.sleep(0.25)
    return True


def pid_alive(pid):
    try:
        os.kill(int(pid), 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    try:   # a zombie has ended
        stat = Path(f'/proc/{int(pid)}/stat').read_text()
        return stat[stat.rindex(')') + 2] != 'Z'
    except (OSError, ValueError, IndexError):
        return True


def lower_priority():
    """The lowest scheduling priority for this process and the tools it starts: a staged build runs beside the game."""
    try:
        if os.name == 'nt':
            import ctypes
            kernel = ctypes.WinDLL('kernel32')
            kernel.GetCurrentProcess.restype = ctypes.c_void_p
            kernel.SetPriorityClass(ctypes.c_void_p(kernel.GetCurrentProcess()), 0x40)   # IDLE_PRIORITY_CLASS
        else:
            os.nice(19)
    except (OSError, AttributeError):
        pass


def relaunch(dest):
    """Start the game in dest without waiting for it, detached from this process (its console and Ctrl+Break)."""
    exe = Path(dest) / GAME_EXE
    if not exe.is_file():
        return None
    extra = {'creationflags': subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == 'nt' else {'start_new_session': True}
    try:
        return subprocess.Popen(plays.game_command(dest), cwd=str(dest), env=plays.game_env(),
                                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                close_fds=True, **extra)
    except OSError as e:
        say(f'cannot start {exe}: {e}')
        return None


# ---- files

def read_json(path):
    try:
        data = json.loads(Path(path).read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return None
    return data if isinstance(data, dict) else None


def write_json(path, data):
    path = Path(path)
    tmp = path.with_name(path.name + '.tmp')
    tmp.write_text(json.dumps(data, indent=1, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
    os.replace(tmp, path)


def exists(path):
    return os.path.lexists(path)


def is_link(path):
    """A symbolic link or (Windows) a directory junction."""
    path = Path(path)
    return path.is_symlink() or bool(getattr(os.path, 'isjunction', lambda p: False)(path))


def make_link(target, link):
    """A link at link to the folder target: a directory junction on Windows (no rights needed), else a symlink."""
    if os.name == 'nt':
        import _winapi
        _winapi.CreateJunction(str(target), str(link))
    else:
        os.symlink(target, link, target_is_directory=True)


def unlink(path):
    """Remove a link itself, never what it points at."""
    try:
        os.unlink(path)
    except (IsADirectoryError, PermissionError):   # a junction on some Pythons
        os.rmdir(path)


def remove_tree(path):
    """Delete path. Links inside it (at any depth) are removed as links first, so nothing they point at is touched."""
    path = Path(path)
    if not exists(path):
        return
    if is_link(path) or not path.is_dir():
        unlink(path) if is_link(path) else path.unlink()
        return
    for dirpath, dirnames, filenames in os.walk(path):
        for d in list(dirnames):
            if is_link(Path(dirpath) / d):
                unlink(Path(dirpath) / d)
                dirnames.remove(d)
    shutil.rmtree(path)


def remove_stage(where):
    """Remove a staging folder after its build was swapped in: its links first."""
    try:
        remove_tree(where)
    except OSError as e:
        say(f'cannot remove {where}: {e}')


def same_disk(a, b):
    return os.stat(a).st_dev == os.stat(b).st_dev


def same_path(a, b):
    return os.path.normcase(os.path.abspath(str(a))) == os.path.normcase(os.path.abspath(str(b)))


def is_inside(child, parent):
    try:
        Path(os.path.normcase(os.path.abspath(child))).relative_to(os.path.normcase(os.path.abspath(parent)))
        return True
    except ValueError:
        return False
