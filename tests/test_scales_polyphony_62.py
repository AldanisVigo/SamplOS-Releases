"""Scales must use independent voices for overlapping notes."""
import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp"

class ScalesPolyphony(unittest.TestCase):
    def test_scales_never_uses_monophonic_direct_pad_voice(self):
        source = read_app_sources(SOURCE)
        self.assertIn("firstStrike && mode != 3", source)
        self.assertIn("startVoice(unsigned(source),unsigned(hit.velocity),true,hit.pitch,", source)
        self.assertIn("sounding->synthLevelKey = hit.physicalKey", source)

if __name__ == "__main__":
    unittest.main()
