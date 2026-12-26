"""Guard the Pad/Arranger shared editor and neutral EQ6 initialisation."""
import pathlib
import unittest
from opensampl_source import read_app_sources

APP = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
LOAD = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_load.cpp').read_text()

class SharedEditor214(unittest.TestCase):
    def test_both_mixers_use_same_eq6_renderer(self):
        self.assertIn('drawEq6Editor(paint, arrangerEq6Params[', APP)
        self.assertIn('drawEq6Editor(paint, eq6Params[', APP)
    def test_both_mixers_use_same_compressor_renderer(self):
        self.assertIn('drawCompressorEditor(-48.f+amount*42.f', APP)
        self.assertIn('drawCompressorEditor(-48.f+insertAmount[', APP)
    def test_both_mixers_use_same_editor_frame(self):
        self.assertGreaterEqual(APP.count('drawInsertEditorFrame(theme);'), 2)
    def test_arranger_eq6_uses_pad_neutral_defaults(self):
        self.assertIn('for (auto& channel : arrangerEq6Params) for (auto& slot : channel)', APP)
        self.assertIn('slot[size_t(b*3)].store(std::log(frequencies[b]/30.0f)/std::log(600.0f));', APP)
        self.assertIn('slot[size_t(b*3+1)].store(0.5f);', APP)
        self.assertIn('slot[size_t(b*3+2)].store(0.4f);', APP)
        self.assertIn('version>=27 ? loadedArrangerEq6[ch][fx][k] : neutral', LOAD)

if __name__ == '__main__': unittest.main()
