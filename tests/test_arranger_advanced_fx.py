from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ArrangerAdvancedFxTests(unittest.TestCase):
    def test_delay_divisions_free_time_ratio_and_effect_output(self):
        with tempfile.TemporaryDirectory() as folder:
            executable = Path(folder) / "arranger-advanced-fx"
            subprocess.run([
                os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I", str(ROOT / "src"), str(ROOT / "tests/arranger_advanced_fx.cpp"),
                "-o", str(executable),
            ], check=True)
            subprocess.run([str(executable)], check=True, timeout=15)
