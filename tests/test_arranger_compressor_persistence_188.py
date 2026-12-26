from pathlib import Path
import unittest

CPP = (Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()
LOAD = (Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_load.cpp').read_text()
SAVE = (Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_save.cpp').read_text()

class ArrangerCompressorPersistence188(unittest.TestCase):
    def test_version_and_block(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', SAVE)
        self.assertIn('ARRANGER_COMPRESSOR_V25', SAVE)
        self.assertIn('loadedCompressorParams', LOAD)
        self.assertIn('arrangerCompressorParams[ch][fx][param].store(', LOAD)
    def test_validates_before_apply(self):
        self.assertIn('!std::isfinite(parameter) || parameter < 0.f || parameter > 1.f', LOAD)
