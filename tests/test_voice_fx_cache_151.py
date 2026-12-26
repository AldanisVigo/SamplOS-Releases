import pathlib
import unittest
from opensampl_source import read_app_sources

SRC = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class VoiceFxCacheContract(unittest.TestCase):
    def test_prepared_coefficients(self):
        self.assertIn("prepareSavedPadInsert(PadInsertAssignment& insert)", SRC)
        self.assertIn("cache.coefficients = preparePadInsert(key);", SRC)
        self.assertIn("c.attack = 1.0f - std::exp", SRC)
        self.assertIn("c.highPass = 1.0f - std::exp", SRC)
    def test_sample_rate_processing_preserved(self):
        self.assertIn("opensampl_fx::processShared(opensampl_fx::Effect::Compressor,", SRC)
        self.assertIn("drivenL = voiceL * driveGain", SRC)
        self.assertIn("fxSaturate(drivenL, kind)", SRC)
        self.assertIn("opensampl_fx::processShared(opensampl_fx::Effect::HighPass,", SRC)

if __name__ == "__main__": unittest.main()
