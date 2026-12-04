# SPDX-License-Identifier: AGPL-3.0-only
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class VocalPitchCorrectionTests(unittest.TestCase):
    def test_pitch_lock_formant_shift_and_bypass(self):
        obj = ROOT / "build/obj"
        objects = [obj / "opensampl/vocal_pitch_correction.o"]
        if sys.platform != "linux" or not all(file.is_file() for file in objects):
            self.skipTest("requires the Linux app build")
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "vocal-pitch-correction"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall",
                            "-Wextra", "-Werror", "-I" + str(ROOT / "src"),
                            str(ROOT / "tests/vocal_pitch_correction.cpp"),
                            *map(str, objects), "-pthread", "-ldl", "-lrt",
                            "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=20)
