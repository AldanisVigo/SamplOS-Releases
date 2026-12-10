import pathlib
import unittest

SOURCE = (pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp").read_text()

class ManualChopPlayhead237(unittest.TestCase):
    def test_chop_waveform_follows_current_audition_pad(self):
        self.assertIn('const float playback = tab == 1 ? chopPlaybackPosition()', SOURCE)
        self.assertIn('chopPreviewPlayhead.store(playhead, std::memory_order_relaxed);', SOURCE)
        self.assertIn('return padPlayhead[size_t(auditionPad)].load', SOURCE)
    def test_main_waveform_follows_current_audition_pad(self):
        self.assertIn('const int playbackPad = manualChopMode.load()\n                ? std::clamp(manualAuditionPad.load(std::memory_order_relaxed), 0, 127) : pad;', SOURCE)
    def test_audio_thread_publishes_audition_position(self):
        self.assertIn('padPlayhead[pad].store(position, std::memory_order_relaxed);', SOURCE)
