"""Regression: live chop audition must not replace the source pattern's drum kit."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources
SRC = read_app_sources(Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

TOOLS = (Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_sample_editing.cpp").read_text()

class ChopSequenceSourceIsolation(unittest.TestCase):
    def test_chop_entry_snapshots_before_audition(self):
        entry = TOOLS.split('void OpenSamplApp::openSampleEditTool(', 1)[1].split('bool OpenSamplApp::sampleEditToolsSurface', 1)[0]
        self.assertLess(entry.index('if (!kit) captureSoundKit(sequence)'), entry.index('manualChopMode.store(mode == 0)'))
    def test_b3_restores_source_instead_of_recapturing_audition_pads(self):
        body = SRC.split('bool OpenSamplApp::assignManualChopsToNewSequence()', 1)[1].split('void OpenSamplApp::chooseSequence(', 1)[0]
        self.assertNotIn('captureSoundKit(current);', body)
        self.assertLess(body.index('restoreSoundKit(current);'), body.index('restoreSoundKit(next);'))
        self.assertIn('captureSoundKit(next);', body)
    def test_arranger_voices_resolve_source_sequence(self):
        self.assertIn("triggerMidiNotes(pattern, int(patternTick), clip.track, clip.id, renderedTick)", SRC)
        self.assertIn("note.durationMicro, track, pattern, clipId, false, note.pitch, -1, note.pan, note.chop,", SRC)
        self.assertIn('playbackSoundKits[size_t(soundSequence)]', SRC)
