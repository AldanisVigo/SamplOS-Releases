import pathlib
import unittest
from opensampl_source import read_app_sources

CPP = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")
HEADER = (pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.h").read_text()

class StopSourceTests(unittest.TestCase):
    def test_stop_button_and_command_request_audio_thread_cleanup(self):
        self.assertGreaterEqual(CPP.count("stopGeneration.fetch_add(1, std::memory_order_release)"), 4)
        self.assertIn('if (action == "os-arrangement-owner")', CPP)
    def test_audio_thread_stops_voices_and_flushes_pending_triggers(self):
        self.assertIn("voices[pad].active = false;", CPP)
        self.assertIn("const unsigned pending = trigger[pad].load(std::memory_order_acquire);", CPP)
        self.assertIn("if (!restartingMidiTake || midiTakePadTrigger[pad].load(std::memory_order_relaxed) != pending)", CPP)
        self.assertIn("lastTrigger[pad] = pending;", CPP)
        self.assertIn("requestedStop != lastStopGeneration", CPP)
    def test_arranger_restart_keeps_the_new_start_and_first_hit_position(self):
        self.assertIn("if (position >= 0 || !playing.load(std::memory_order_acquire))", CPP)
        self.assertIn("pendingMidiTakeSeek.store(at, std::memory_order_release);", CPP)
        self.assertIn("const int64_t absolute = pending >= 0 ? pending : midiAbsoluteTick.load", CPP)
        self.assertIn("pendingMidiTakeSeek.compare_exchange_strong(expected, -1", CPP)
    def test_meters_and_filter_tails_clear(self):
        self.assertIn("meterPeakL[pad].store(0.0f", CPP)
        self.assertIn("filterL = 0.0f;", CPP)
        self.assertIn("stopGeneration {0}", HEADER)
