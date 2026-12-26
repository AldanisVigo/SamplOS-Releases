"""Regression: the legacy playlist callback must not fire patterns on audio-only tracks."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

ROOT = Path(__file__).resolve().parents[1]

class TrackPlaybackRoutingTests(unittest.TestCase):
    def test_legacy_playlist_guards_track_types(self):
        source = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
        body = source.split('playback->visitPatterns(absolute,', 1)[1].split('midiPhase +=', 1)[0]
        self.assertIn('clip.track < 0', body)
        self.assertIn('playlistTrackTypes[size_t(clip.track)]', body)
        self.assertLess(body.index('if (!allowsPattern(type)) return;'), body.index('triggerMidiNotes('))

if __name__ == '__main__':
    unittest.main()
