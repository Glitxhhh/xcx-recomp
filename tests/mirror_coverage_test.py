"""Run with python tests/mirror_coverage_test.py. No GPU or game files required."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class MirrorCoverage(unittest.TestCase):
    def test_ranges(self):
        work = ROOT / "build" / "test" / "mirror_coverage"
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ("check.exe" if os.name == "nt" else "check")
        subprocess.run([os.environ.get("XCX_CLANG") or "clang", "-Wall", "-I", "runtime",
                        "tests/mirror_coverage_check.c", "-o", exe], cwd=ROOT, check=True)
        subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
