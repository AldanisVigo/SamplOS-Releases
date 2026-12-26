"""Focused source invariants; these do not replace a C++ compile or device test."""
import pathlib
import unittest
from opensampl_source import read_app_sources
ROOT = pathlib.Path(__file__).resolve().parents[1]
H = (ROOT / "src/opensampl/opensampl_app.h").read_text()
C = read_app_sources(ROOT / "src/opensampl/opensampl_app.cpp")
class V8SourceTests(unittest.TestCase):
    def test_eight_banks(self):
        self.assertIn("std::array<Slot, 128>", H)
        self.assertIn("std::array<Voice, 256>", H)
    def test_capture_audio_thread_ack(self):
        self.assertIn("if (capture == 2) captureState.store(3", C)
        self.assertIn("captureState.load(std::memory_order_acquire) == 3", C)
        self.assertNotIn("captureEnabled", C)
    def test_sequencer_gated_voices(self):
        self.assertIn("voice.sequenced = fromSequencer", C)
        self.assertIn("const int pitch = midi_grid::drum_key_for_pad(int(pad));", C)
        self.assertIn("startVoice(pad, velocity, true, 60, 16, 0, -1, pattern, 0, false, pitch,", C)
    def test_browser_snapshot(self):
        self.assertIn("std::atomic_store(&browserFiles", C)
        self.assertIn("std::atomic_load(&browserFiles)", C)
if __name__ == "__main__": unittest.main()
