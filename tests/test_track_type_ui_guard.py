"""Static regression checks for the legacy playlist track-type UI bridge."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp'

class TrackTypeUiGuardTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = read_app_sources(SOURCE)

    def test_reject_incompatible_reclassification(self):
        self.assertIn('if (compatible) {\n                playlistTrackTypes', self.source)
        self.assertIn('clip.kind == opensampl_playlist::Kind::Audio && !allowsAudio(nextType)', self.source)

    def test_drag_guard_checks_destination_type(self):
        self.assertIn('allowsAudio(destinationType)', self.source)
        self.assertIn('allowsPattern(destinationType)', self.source)

    def test_audio_clips_are_visible(self):
        self.assertIn('c.kind == opensampl_playlist::Kind::Audio ? "A:" : "P"', self.source)

if __name__ == '__main__':
    unittest.main()
