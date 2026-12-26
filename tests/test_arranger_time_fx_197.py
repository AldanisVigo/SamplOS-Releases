import pathlib
import unittest
from opensampl_source import read_app_header, read_app_sources
ROOT = pathlib.Path(__file__).resolve().parents[1] / 'src' / 'opensampl'
APP = read_app_sources(ROOT / 'opensampl_app.cpp')
LOAD = (ROOT / 'opensampl_project_load.cpp').read_text()
SAVE = (ROOT / 'opensampl_project_save.cpp').read_text()
HEAD = read_app_header(ROOT / 'opensampl_app.h')
DSP = (ROOT / 'arranger_input_fx.h').read_text()
META = (ROOT / 'shared_arranger_fx_parameters.h').read_text()
class ArrangerTimeFx197(unittest.TestCase):
    def test_runtime_wiring(self):
        self.assertIn('slot.timeExtra[param] = arrangerTimeFxParams[ch][fx][param].load', APP)
        self.assertIn('snapshotInsert(slot, ch, fx, arrangerChannelFxAmount[ch][fx]', APP)
        self.assertIn('snapshotInsert(slot, 33, fx, arrangerInputFxAmount[fx]', APP)
        self.assertIn('s.timeExtra[0], s.timeExtra[1], s.timeExtra[2]', DSP)
        self.assertIn('arrangerTimeFxParams', HEAD)
    def test_controls(self):
        self.assertIn('type == 6 || type == 7', APP)
        self.assertIn('legacyType == 6 || legacyType == 7', META)
    def test_persistence(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', SAVE)
        self.assertIn('ARRANGER_TIME_FX_V26', SAVE)
        self.assertIn('version >= 26 ? loadedTimeFxParams', LOAD)
if __name__ == '__main__': unittest.main()
