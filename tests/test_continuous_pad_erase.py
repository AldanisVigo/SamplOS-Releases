"""Source-level regression checks for transport-aware held-pad erase."""
from pathlib import Path
import unittest
from opensampl_source import read_app_header, read_app_sources

ROOT = Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
HEADER = read_app_header(ROOT / 'src/opensampl/opensampl_app.h')

class ContinuousPadEraseTests(unittest.TestCase):
    def test_separate_held_pad_and_consumed_release_states(self):
        self.assertIn('erasePadHeld', HEADER)
        self.assertIn('erasePadTargets', HEADER)
        self.assertIn('std::exchange(erasePadTargets[size_t(event.pad)], 0)', CPP)

    def test_service_uses_playhead_and_removes_notes(self):
        block = CPP.split('void OpenSamplApp::serviceHeldPadErase() {', 1)[1].split('void OpenSamplApp::service(Hardware&)', 1)[0]
        for token in ('midiAbsoluteTick.load', 'eraseLastTick', 'erasePadHeld', 'midiEditor.checkpoint()', 'notes.erase(', 'publishMidi()'):
            self.assertIn(token, block)
        self.assertIn('serviceHeldPadErase();', CPP.split('void OpenSamplApp::service(Hardware& hardware) {',1)[1][:650])

    def test_stopped_confirm_remains(self):
        self.assertIn('clearPadConfirm.store(target)', CPP)
        self.assertIn('else if (std::atomic_load(&slots[size_t(target)].sample))', CPP)

if __name__ == '__main__': unittest.main()
