from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class FreshChopSequence246(unittest.TestCase):
    def test_chop_sequence_clears_orphan_notes_and_publishes(self):
        body = SOURCE.split('bool OpenSamplApp::assignManualChopsToNewSequence() {', 1)[1].split('void OpenSamplApp::chooseSequence(', 1)[0]
        self.assertIn('return note.pattern == next;', body)
        self.assertIn('publishMidi();', body)
        self.assertLess(body.index('return note.pattern == next;'), body.index('sequenceCreated[size_t(next)].store(true);'))

    def test_switch_clears_held_pad_flags(self):
        body = SOURCE.split('void OpenSamplApp::chooseSequence(int index, bool stopVoices) {', 1)[1].split('void OpenSamplApp::duplicateSequence(', 1)[0]
        self.assertIn('for (auto& padHeld : held) padHeld.store(false', body)
