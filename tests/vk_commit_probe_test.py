"""Run with python tests/vk_commit_probe_test.py. Requires Clang and the Vulkan headers."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class DeviceCommit(unittest.TestCase):
    def test_allocation_and_readings(self):
        work = ROOT / "build" / "test" / "vk_commit_probe"
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ("check.exe" if os.name == "nt" else "check")
        subprocess.run([os.environ.get("XCX_CLANG") or "clang", "-Wall", "-I", "runtime",
                        "tests/vk_commit_probe_check.c", "-o", exe], cwd=ROOT, check=True)
        lines = subprocess.check_output([exe], text=True).splitlines()
        self.assertEqual(len(lines), 9)
        for line in lines[:6]:
            self.assertIn("commit unavailable", line)
        self.assertIn("-32.00 MiB", lines[6])
        for line in lines[6:8]:
            self.assertIn("no clear charge", line)
        self.assertIn("charge observed", lines[8])


if __name__ == "__main__":
    unittest.main()
