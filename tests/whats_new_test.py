"""Changelog fragments -> release-notes.json (tools/gather_changelog.py --release) -> <game folder>/whats-new.json
(installer/whats_new.py, called by Setup's cleanup step). No game files, no game boot.

    python tests/whats_new_test.py
"""
import io
import json
import sys
import tempfile
import os
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
sys.path.insert(0, str(ROOT))
import gather_changelog as gc  # noqa: E402
import make_release as mr  # noqa: E402
from installer import whats_new  # noqa: E402

FRAGMENTS = {
    '261.md': 'area: Graphics\nhighlight: Bloom\nsetting: XCX_BLOOM\npicture: bloom.png\n'
              '- A Bloom setting on the Graphics tab (#261, by TechnoOerba)\n- Bloom follows the sun (by WarpedEdge)\n',
    '204.md': 'area: Game and menus\n- 30 manual save slots as pages (#204, by WarpedEdge)\n',
    '300.md': 'area: Crashes\n- Crash after landing (#232)\n',
    '301.md': 'area: Internal\n- Faster tests (by Helper)\n',
    '302.md': 'area: Mods\nhighlight: Mod folders\n- Mods load from subfolders (#302, by technooerba, Fainted93)\n',
}


class Release:
    """A temporary repository: changelog/, CHANGELOG.md and the notes file, then Setup's side."""

    def __init__(self, files):
        self.tmp = tempfile.TemporaryDirectory()
        self.base = Path(self.tmp.name)
        self.dir = self.base / 'changelog'
        self.dir.mkdir()
        for name, text in files.items():
            (self.dir / name).write_text(text, encoding='utf-8')
        self.notes = self.base / 'release-notes.json'

    def release(self, version='0.2.1'):
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            return gc.main(['--release', version, '--dir', str(self.dir), '--changelog', str(self.base / 'CHANGELOG.md'),
                            '--notes', str(self.notes)])

    def install(self, release='0.2.1+973c626', dev=False, carry=True):
        """Setup on a folder: the release folder holds the notes when carry, the game folder is returned."""
        pkg, game = self.base / 'pkg', self.base / 'game'
        pkg.mkdir(exist_ok=True)
        game.mkdir(exist_ok=True)
        (pkg / 'release-notes.json').unlink(missing_ok=True)
        if carry and self.notes.is_file():
            (pkg / 'release-notes.json').write_bytes(self.notes.read_bytes())
        layout = SimpleNamespace(root=pkg, dev=dev, release=release)
        return whats_new.write(layout, game), game / 'whats-new.json'

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.tmp.cleanup()


class NotesTest(unittest.TestCase):
    def test_fragments_to_whats_new_json(self):
        with Release(FRAGMENTS) as r:
            self.assertEqual(r.release(), 0)
            self.assertEqual(r.install()[0], 'written')
            got = json.loads(r.install()[1].read_text(encoding='utf-8'))
        self.assertEqual(got['version'], '0.2.1')
        self.assertEqual([s['name'] for s in got['sections']], ['Crashes', 'Graphics', 'Game and menus', 'Mods'])
        graphics = next(s for s in got['sections'] if s['name'] == 'Graphics')
        self.assertEqual(graphics['lines'], ['A Bloom setting on the Graphics tab', 'Bloom follows the sun'])
        self.assertEqual(next(s for s in got['sections'] if s['name'] == 'Crashes')['lines'], ['Crash after landing'])

    def test_highlights_carry_setting_and_picture(self):
        with Release(FRAGMENTS) as r:
            r.release()
            self.assertEqual(r.install()[0], 'written')
            got = json.loads(r.install()[1].read_text(encoding='utf-8'))
        self.assertEqual(got['highlights'], [
            {'title': 'Bloom', 'text': 'A Bloom setting on the Graphics tab', 'setting': 'XCX_BLOOM',
             'picture': 'bloom.png'},
            {'title': 'Mod folders', 'text': 'Mods load from subfolders', 'setting': '', 'picture': ''}])

    def test_contributors_once_in_order_and_internal_stays_out_of_sections(self):
        with Release(FRAGMENTS) as r:
            r.release()
            notes = json.loads(r.notes.read_text(encoding='utf-8'))
        # PR order: 204 WarpedEdge, 261 TechnoOerba (WarpedEdge again), 301 Helper, 302 technooerba (same person), Fainted93
        self.assertEqual(notes['contributors'], ['WarpedEdge', 'TechnoOerba', 'Helper', 'Fainted93'])
        self.assertNotIn('Internal', [s['name'] for s in notes['sections']])
        self.assertFalse(any('Faster tests' in line for s in notes['sections'] for line in s['lines']))

    def test_no_fragments_no_notes_no_file(self):
        with Release({}) as r:
            self.assertEqual(r.release(), 1)   # gather_changelog: nothing to gather
            self.assertFalse(r.notes.exists())
            self.assertEqual(r.install(), ('none', r.base / 'game' / 'whats-new.json'))
            self.assertFalse((r.base / 'game' / 'whats-new.json').exists())

    def test_only_internal_fragments_give_empty_lists(self):
        with Release({'5.md': 'area: Internal\n- Docs (by Helper)\n'}) as r:
            r.release()
            r.install()
            got = json.loads((r.base / 'game' / 'whats-new.json').read_text(encoding='utf-8'))
        self.assertEqual((got['highlights'], got['sections'], got['contributors']), ([], [], ['Helper']))

    def test_stale_or_wrong_version_is_not_shown(self):
        with Release(FRAGMENTS) as r:
            r.release('0.2.1')
            self.assertEqual(r.install('0.2.1')[0], 'written')
            # a test build of another version: the old file is removed rather than left to describe the wrong version
            self.assertEqual(r.install('0.3.0+abc')[0], 'removed')
            self.assertFalse((r.base / 'game' / 'whats-new.json').exists())

    def test_dev_checkout_and_package_without_notes_write_nothing(self):
        with Release(FRAGMENTS) as r:
            r.release()
            self.assertEqual(r.install('0.2.1-dev+abc', dev=True)[0], 'none')
            self.assertEqual(r.install(carry=False)[0], 'none')

    def test_broken_notes_file_is_ignored(self):
        with Release(FRAGMENTS) as r:
            r.release()
            r.install()
            r.notes.write_text('{not json', encoding='utf-8')
            self.assertEqual(r.install()[0], 'removed')

    def test_bad_highlight_markers_are_refused(self):
        bad = {
            'setting: XCX_A\n- x': 'go with a "highlight',
            'highlight: T\nsetting: bloom\n- x': 'settings key',
            'highlight: T\npicture: ../x.png\n- x': 'plain file name',
            'highlight: T\npicture: x.webp\n- x': 'reads PNG and JPEG',
            'highlight: T\nhighlight: U\n- x': 'twice',
        }
        for body, why in bad.items():
            with Release({'9.md': 'area: Graphics\n' + body + '\n'}) as r, self.subTest(body=body):
                err = io.StringIO()
                with redirect_stderr(err), redirect_stdout(io.StringIO()):
                    code = gc.main(['--check', '--dir', str(r.dir)])
                self.assertEqual(code, 1)
                self.assertIn(why, err.getvalue())
        with Release({'9.md': 'area: Internal\nhighlight: T\n- x\n'}) as r:
            with redirect_stderr(io.StringIO()), redirect_stdout(io.StringIO()):
                self.assertEqual(gc.main(['--check', '--dir', str(r.dir)]), 1)

    def test_prerelease_notes_match_only_their_own_package(self):
        with Release(FRAGMENTS) as r:
            r.release('0.3.0-rc1')
            self.assertEqual(r.install('0.3.0-rc1+abc123')[0], 'written')
            self.assertEqual(r.install('0.3.0+abc123')[0], 'removed')

    def test_credits_split_at_commas_and_and(self):
        self.assertEqual(gc.split_line('- Text (#12, by A and B, C)'), ('Text', ['A', 'B', 'C']))
        self.assertEqual(gc.split_line('- Text (by A)'), ('Text', ['A']))
        self.assertEqual(gc.split_line('- Text (#12)'), ('Text', []))

    def test_text_that_cannot_be_utf8_leaves_no_file(self):
        with Release(FRAGMENTS) as r:
            r.release()
            r.install()
            notes = json.loads(r.notes.read_text(encoding='utf-8'))
            notes['highlights'][0]['title'] = '\ud800'
            r.notes.write_text(json.dumps(notes), encoding='utf-8')
            with self.assertRaises(ValueError):
                r.install()
            self.assertEqual(sorted(p.name for p in (r.base / 'game').iterdir()), [])

    def test_deeply_nested_notes_are_ignored(self):
        with Release(FRAGMENTS) as r:
            r.release()
            r.notes.write_text('[' * 100000 + ']' * 100000)
            self.assertEqual(r.install()[0], 'none')

    def test_a_failed_write_leaves_no_old_file_and_no_temp(self):
        with Release(FRAGMENTS) as r:
            r.release()
            r.install()
            game = r.base / 'game'
            with mock.patch('installer.whats_new.os.replace', side_effect=PermissionError('locked')):
                with self.assertRaises(OSError):
                    r.install()
            self.assertEqual(sorted(p.name for p in game.iterdir()), [])

    def test_bare_highlight_and_a_credit_without_its_comma_are_refused(self):
        cases = {'area: Graphics\nhighlight:\n- x\n': 'needs a title',
                 'area: Graphics\n- Thing (#12 by A)\n': 'credits look like'}
        for body, why in cases.items():
            with Release({'9.md': body}) as r, self.subTest(body=body):
                err = io.StringIO()
                with redirect_stderr(err), redirect_stdout(io.StringIO()):
                    self.assertEqual(gc.main(['--check', '--dir', str(r.dir)]), 1)
                self.assertIn(why, err.getvalue())

    def test_only_the_exact_release_tag_ships_the_notes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'VERSION').write_text('0.2.1\n')
            (root / 'release-notes.json').write_text('{}')

            def ships(env, tags):
                done = SimpleNamespace(returncode=0, stdout=''.join(t + '\n' for t in (tags or [])))
                with mock.patch.object(mr, 'ROOT', root), mock.patch.dict(os.environ, env, clear=False), \
                        mock.patch.object(mr.subprocess, 'run', return_value=done):
                    return mr.ships_notes()
            clean = {'GITHUB_REF_NAME': '', 'GITHUB_REF_TYPE': ''}
            self.assertTrue(ships({'GITHUB_REF_NAME': 'v0.2.1', 'GITHUB_REF_TYPE': 'tag'}, None))
            self.assertTrue(ships(clean, ['v0.2.1']))
            self.assertTrue(ships(clean, ['test-x', 'v0.2.1']))
            self.assertTrue(ships({'GITHUB_REF_NAME': '', 'GITHUB_REF_TYPE': 'tag'}, ['v0.2.1']))
            self.assertFalse(ships({'GITHUB_REF_NAME': 'test-fixes', 'GITHUB_REF_TYPE': 'tag'}, None))
            self.assertFalse(ships({'GITHUB_REF_NAME': 'release-0.2', 'GITHUB_REF_TYPE': 'branch'}, None))
            self.assertFalse(ships(clean, ['test-0.2.1-rc1']))
            self.assertFalse(ships(clean, []))
            (root / 'release-notes.json').unlink()
            self.assertFalse(ships({'GITHUB_REF_NAME': 'v0.2.1', 'GITHUB_REF_TYPE': 'tag'}, None))


if __name__ == '__main__':
    unittest.main()
