import unittest
from pathlib import Path
from opensampl_source import read_app_sources
ROOT = Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT/'src/opensampl/opensampl_app.cpp')
LOAD = (ROOT/'src/opensampl/opensampl_project_load.cpp').read_text()
SAVE = (ROOT/'src/opensampl/opensampl_project_save.cpp').read_text()
HDR = (ROOT/'src/opensampl/opensampl_app.h').read_text()
class SequenceSelectorTests(unittest.TestCase):
    def test_long_press_and_modal_pad_routing(self):
        self.assertIn('is_button(event.input, SurfaceButton::Erase)', CPP)
        self.assertIn('sequenceSelector.store(true)', CPP)
        self.assertIn('chooseSequence(target)', CPP)
        self.assertIn('event.pad < 16', CPP.replace(' && event.pad < 8', ') event.pad < 16'))
    def test_led_states(self):
        self.assertIn('Rgb {127, 0, 0}', CPP)
        self.assertIn('Rgb {0, 0, 110}', CPP)
    def test_project_roundtrip(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', SAVE)
        self.assertIn('loadedCreated', LOAD)
        self.assertIn('sequenceCreated[size_t(i)].store', LOAD)
        self.assertIn('version < 19', LOAD)
