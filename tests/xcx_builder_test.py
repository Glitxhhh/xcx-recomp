"""Tests for tools/xcx_builder (Rust) and tools/build_builder.py."""
import hashlib
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import build_builder  # noqa: E402


def find_built_binary():
    exe = 'xcx-builder.exe' if os.name == 'nt' else 'xcx-builder'
    for p in (ROOT / 'toolchain' / 'builder' / exe,
              ROOT / 'tools' / 'xcx_builder' / 'target' / 'release' / exe):
        if p.is_file():
            return p
    return None


class XcxBuilderTests(unittest.TestCase):
    def test_the_crates_own_tests(self):
        cargo = build_builder.find_cargo()
        if cargo is None:
            self.skipTest('no cargo')
        r = subprocess.run([str(cargo), 'test', '--locked', '--manifest-path', str(build_builder.CRATE / 'Cargo.toml')],
                           capture_output=True, text=True, encoding='utf-8', errors='replace')
        self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-3000:])

    def test_identity_is_deterministic(self):
        a = build_builder.identity()
        b = build_builder.identity()
        self.assertEqual(a, b)
        self.assertEqual(len(a), 64)

    def test_sha256_subcommand_matches_hashlib(self):
        exe = find_built_binary()
        if exe is None:
            self.skipTest('xcx-builder binary not built yet')
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / 'sample.bin'
            data = (b'Xenoblade Chronicles X Recomp\n' * 50000)
            p.write_bytes(data)
            expected = hashlib.sha256(data).hexdigest()
            r = subprocess.run([str(exe), 'sha256', str(p), '--progress'],
                               capture_output=True, text=True, check=True)
            self.assertEqual(r.stdout.strip(), expected)
            self.assertIn('"event":"progress"', r.stderr)


if __name__ == '__main__':
    unittest.main()
