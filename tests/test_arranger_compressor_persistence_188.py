from pathlib import Path
import unittest

CPP = (Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()

class ArrangerCompressorPersistence188(unittest.TestCase):
    def test_version_and_block(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', CPP)
        self.assertIn('ARRANGER_COMPRESSOR_V25', CPP)
        self.assertIn('loadedCompressorParams', CPP)
        self.assertIn('arrangerCompressorParams[ch][fx][param].store(', CPP)
    def test_validates_before_apply(self):
        self.assertIn('!std::isfinite(parameter) || parameter < 0.f || parameter > 1.f', CPP)
