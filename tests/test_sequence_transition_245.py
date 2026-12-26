from pathlib import Path
import unittest
from opensampl_source import read_app_sources

CPP = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class SequenceTransitionContract(unittest.TestCase):
    def test_voice_flush_on_sequence_change(self):
        section = CPP.split('void OpenSamplApp::chooseSequence(int index, bool stopVoices) {', 1)[1].split('void OpenSamplApp::duplicateSequence(', 1)[0]
        self.assertIn('stopGeneration.fetch_add(1, std::memory_order_release);', section)
        self.assertIn('captureSoundKit(previous);', section)
        self.assertIn('restoreSoundKit(index);', section)

    def test_chop_sequence_starts_without_step_events(self):
        section = CPP.split('bool OpenSamplApp::assignManualChopsToNewSequence() {', 1)[1].split('void OpenSamplApp::chooseSequence(', 1)[0]
        self.assertIn('for (auto& lane : patterns[size_t(next)])', section)
        self.assertIn('sequenceBars[size_t(next)].store(1);', section)
        self.assertIn('stopGeneration.fetch_add(1, std::memory_order_release);', section)

    def test_copy_captures_active_sound_kit_first(self):
        section = CPP.split('void OpenSamplApp::duplicateSequence(int source, int destination) {', 1)[1].split('void OpenSamplApp::surface(', 1)[0]
        self.assertLess(section.index('captureSoundKit(activePattern.load());'), section.index('if (sequenceKits[size_t(source)])'))
