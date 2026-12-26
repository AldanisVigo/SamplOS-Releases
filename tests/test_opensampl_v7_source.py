"""Source-structure regression checks; not a C++ build or device tests."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources
ROOT = Path(__file__).resolve().parents[1] / 'src' / 'opensampl'
H = (ROOT / 'opensampl_app.h').read_text()
C = read_app_sources(ROOT / 'opensampl_app.cpp')
LOAD = (ROOT / 'opensampl_project_load.cpp').read_text()
SAVE = (ROOT / 'opensampl_project_save.cpp').read_text()
class BankTests(unittest.TestCase):
    def test_128_slots(self):
        self.assertIn('std::array<Slot, 128>', H)
        self.assertIn('std::array<Voice, 256>', H)
    def test_128_pattern_lanes(self):
        self.assertIn('std::atomic<uint8_t>, 16>, 128>, 128>', H)
    def test_bank_selection(self):
        self.assertIn("ch > 'H'", C)
        self.assertIn('delta % 8', C)
    def test_project_format(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', SAVE)
        self.assertIn('version < 7 || version > 73', LOAD)
        self.assertIn('std::array<Row,128>', LOAD)
if __name__ == '__main__': unittest.main()
