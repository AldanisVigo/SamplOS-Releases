"""Ensure individual pad edits never capture all live pads into a sequence."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources
SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class SequencePadIsolation(unittest.TestCase):
    def test_scoped_capture_only_updates_one_pad(self):
        body = SOURCE.split('void OpenSamplApp::captureSoundKitPad(',1)[1].split('void OpenSamplApp::captureSoundKit(',1)[0]
        self.assertIn('(*sequenceKits[size_t(sequence)])[pad]',body)
        self.assertNotIn('for (size_t i=0; i<slots.size(); ++i)',body)
        self.assertIn('publishSequenceSoundKit(sequence);',body)
    def test_assign_does_not_capture_all_pads(self):
        body = SOURCE.split('bool OpenSamplApp::assignFile(',1)[1].split('void OpenSamplApp::loadSamples(',1)[0]
        self.assertNotIn('captureSoundKit(',body)
    def test_manual_chop_sequence_remains_independent(self):
        body = SOURCE.split('bool OpenSamplApp::assignManualChopsToNewSequence()',1)[1].split('void OpenSamplApp::chooseSequence(',1)[0]
        self.assertNotIn('captureSoundKit(current);',body)
        self.assertIn('restoreSoundKit(current);',body)
        self.assertIn('captureSoundKit(next);',body)
        self.assertIn('restoreSoundKit(next);',body)
