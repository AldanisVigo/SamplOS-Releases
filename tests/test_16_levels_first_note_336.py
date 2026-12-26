import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class LevelsFirstNoteRecording(unittest.TestCase):
    def test_no_count_in_accepts_first_performance_hit(self):
        self.assertIn('const bool levelTakeReady = sequenceRecordReady.load(std::memory_order_acquire) ||', SOURCE)
        self.assertIn('!countInEnabled.load(std::memory_order_relaxed)', SOURCE)
        self.assertIn('&& levelTakeReady)', SOURCE)

    def test_count_in_remains_controlled_by_shift_pad4(self):
        self.assertIn('if (physical == 3) countInEnabled.store(!countInEnabled.load());', SOURCE)
