import pathlib
import unittest
from opensampl_source import read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
HEADER = (ROOT / 'src/opensampl/opensampl_app.h').read_text()

class ArrangementAutoPublicationTests(unittest.TestCase):
    def test_midi_edits_publish(self):
        segment = CPP.split('void OpenSamplApp::publishMidi() {', 1)[1].split('\n}', 1)[0]
        self.assertIn('publishTypedArrangement();', segment)

    def test_playlist_edits_publish(self):
        segment = CPP.split('void OpenSamplApp::publishPlaylist() {', 1)[1].split('\n}', 1)[0]
        self.assertIn('publishTypedArrangement();', segment)

    def test_failed_publication_preserves_snapshot(self):
        segment = CPP.split('void OpenSamplApp::publishTypedArrangement() {', 1)[1].split('\n}', 1)[0]
        self.assertIn('publishLegacySong(', segment)
        self.assertIn('typedArrangementSyncOk.store(result.ok', segment)
        self.assertIn('if (result.ok)', segment)
        self.assertIn('typedArrangementSyncRevision.fetch_add', segment)

    def test_playback_remains_disabled(self):
        self.assertIn('typedArrangementEnabled {false}', HEADER)

if __name__ == '__main__':
    unittest.main()
