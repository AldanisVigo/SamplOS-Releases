"""Regression guards for fresh-project MIDI sound-kit publication."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
SESSION = (Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_session.cpp').read_text()

class NewProjectSoundKitTests(unittest.TestCase):
    def test_new_project_initializes_first_sequence_snapshot(self):
        body = SESSION.split('bool OpenSamplApp::resetEmptyProject() {', 1)[1].split('bool OpenSamplApp::loadProject()', 1)[0]
        self.assertIn('captureSoundKit(0);', body)

    def test_assign_file_publishes_sequence_snapshot(self):
        body = SOURCE.split('bool OpenSamplApp::assignFile(', 1)[1].split('void OpenSamplApp::loadSamples(', 1)[0]
        self.assertIn('captureSoundKitPad(activePattern.load(std::memory_order_relaxed), pad);', body)

    def test_chopping_publishes_sequence_snapshot(self):
        body = SOURCE.split('bool OpenSamplApp::chopSample(', 1)[1].split('OpenSamplApp::~OpenSamplApp()', 1)[0]
        self.assertIn('const int sequence = activePattern.load(std::memory_order_relaxed);', body)
        self.assertIn('const unsigned destination = firstPad + i;', body)
        self.assertIn('captureSoundKitPad(sequence, destination);', body)

    def test_sequencer_uses_saved_kit_not_live_pad(self):
        body = SOURCE.split('OpenSamplApp::Voice* OpenSamplApp::startVoice(', 1)[1].split('voice.sample =', 1)[0]
        self.assertIn('if (soundSequence >= 0 && !sound && !instrument) return nullptr;', body)

if __name__ == '__main__': unittest.main()
