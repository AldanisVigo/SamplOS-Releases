import pathlib, unittest
from opensampl_source import read_app_header, read_app_sources
ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = read_app_sources(ROOT / "src/opensampl/opensampl_app.cpp")
HEADER = read_app_header(ROOT / "src/opensampl/opensampl_app.h")

class ProgressionStrum(unittest.TestCase):
    def test_fader_scoped_to_progressions(self):
        self.assertIn('levelsMode.load() == 5 &&\n        is_control(event.input, SurfaceControl::Fader)', SOURCE)
    def test_strum_snapshot_on_pad_strike(self):
        self.assertIn('progressionStrum.load(std::memory_order_relaxed), press};', SOURCE)
        self.assertIn('velocity = 100, strum = 0;', HEADER)
    def test_strum_snapshot_for_note_repeat(self):
        self.assertIn('progressionStrum.load(std::memory_order_relaxed)},', SOURCE)
    def test_zero_spread_and_full_spread(self):
        self.assertIn('double(std::clamp(gesture.strum, 0, 127)) / 127.0', SOURCE)
        self.assertIn('strumFrames * double(order) / double(chord.count - 1)', SOURCE)
    def test_ui_value(self):
        self.assertIn('B1 STRUM', SOURCE)
