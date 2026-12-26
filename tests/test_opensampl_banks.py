import pathlib
import unittest
from opensampl_source import read_app_sources
ROOT = pathlib.Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / "src/opensampl/opensampl_app.cpp")
LOAD = (ROOT / "src/opensampl/opensampl_project_load.cpp").read_text()
SAVE = (ROOT / "src/opensampl/opensampl_project_save.cpp").read_text()
HEADER = (ROOT / "src/opensampl/opensampl_app.h").read_text()
class BankSourceTests(unittest.TestCase):
    def test_128_slots_and_voices(self):
        self.assertIn("std::array<Slot, 128> slots", HEADER)
        self.assertIn("std::array<Voice, 256> voices", HEADER)
    def test_pattern_grid_has_128_lanes(self):
        self.assertIn("std::array<std::array<std::array<std::atomic<uint8_t>, 16>, 128>, 128>", HEADER)
    def test_bank_selection_and_release_tracking(self):
        self.assertIn('action == "os-bank"', CPP)
        self.assertIn('physicalPadBank[physical].load()', CPP)
    def test_physical_bank_leds_follow_current_context(self):
        self.assertIn('const bool sequenceBank = sequenceSelector.load()', CPP)
        self.assertIn('(sequenceBank || songPicker) ? pickerBank : activeBank.load()', CPP)
        self.assertIn('songPicker ? classicSongBank.load() : sequenceSelectorBank.load()', CPP)
        self.assertIn('lights.bank(i, int(i) == indicatedBank)', CPP)
    def test_current_format_only(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', SAVE)
        self.assertIn('version < 7 || version > 73', LOAD)
        self.assertNotIn('version != 6', CPP)
if __name__ == "__main__": unittest.main()
