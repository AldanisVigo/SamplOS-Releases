import pathlib, unittest
from opensampl_source import read_app_sources
s=read_app_sources(pathlib.Path(__file__).resolve().parents[1]/"src/opensampl/opensampl_app.cpp")
class ProgressionLayout(unittest.TestCase):
    def test_no_diagnostics_overlay(self):
        self.assertNotIn('text("AUDIO " + juce::String(levelAudioOwner',s)
    def test_status_below_pad_grid(self):
        self.assertIn('"B1 STRUM "',s)
        self.assertIn('9, 214, 302, 11, 8, blue',s)
    def test_b1_direction_toggle(self):
        self.assertIn('progressionStrumDown.store(!progressionStrumDown.load());',s)
