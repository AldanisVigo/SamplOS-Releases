"""Regression guards for the 16 Levels Progression-only voice budget."""
import pathlib
import unittest
from opensampl_source import read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
HEADER = (ROOT / 'src/opensampl/opensampl_app.h').read_text()

class ProgressionPolyphony319(unittest.TestCase):
    def test_progression_limit_and_oldest_note_stealing(self):
        self.assertIn('progressionCount >= maxProgressionVoices', CPP)
        self.assertIn('maxProgressionVoices = 8', HEADER)
        self.assertIn('voiceIndex = oldestProgression;', CPP)
        self.assertIn('voices[i].progressionVoice', CPP)

    def test_other_midi_voices_keep_existing_pool(self):
        self.assertIn('constexpr unsigned poolSize = 128u;', CPP)
        self.assertIn('if (stealProgression)', CPP)
        self.assertIn('bool progressionVoice = false', HEADER)

    def test_progression_tag_follows_scheduled_hit(self):
        self.assertIn('mode == 6, mode == 5, mode == 6 ? key : -1', CPP)
        self.assertIn('0, hit.progression,', CPP)

if __name__ == '__main__': unittest.main()
