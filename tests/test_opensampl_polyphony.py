import pathlib
import unittest
from opensampl_source import read_app_sources
ROOT = pathlib.Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / "src/opensampl/opensampl_app.cpp")
HEADER = (ROOT / "src/opensampl/opensampl_app.h").read_text()

class MidiVoiceSourceTests(unittest.TestCase):
    def test_separate_midi_voice_pool(self):
        self.assertIn("std::array<Voice, 256> voices", HEADER)
        self.assertIn("maxActiveVoices = 32", HEADER)
        self.assertIn("makeVoiceRoom(voiceIndex, instrument && instrument->patch.bell.bank ? 2u : 1u)", CPP)
        self.assertIn("const unsigned pad = voice.pad;", CPP)
    def test_note_pitch_and_duration(self):
        self.assertIn("std::exp2((semitones + playedPitch - 60) / 12.0)", CPP)
        self.assertIn("midi_grid::sampler_pitch_for_note(note.lane, note.pitch), note.length", CPP)
        self.assertIn("voice.durationSeconds", CPP)
        self.assertIn("voice.releaseStarted", CPP)
    def test_stop_clears_all_voices(self):
        self.assertIn("for (auto& voice : voices) {", CPP)
        self.assertIn("if (voice.externalNote >= 0) finishVoiceRecording(voice);\n            voice.active = false;", CPP)
if __name__ == "__main__": unittest.main()
