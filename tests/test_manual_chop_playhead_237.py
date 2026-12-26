import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class ManualChopPlayhead237(unittest.TestCase):
    def test_chop_waveform_follows_current_audition_pad(self):
        self.assertIn('const float playback = tab == 1 ? chopPlaybackPosition()', SOURCE)
        self.assertIn('chopPreviewPlayhead.store(playhead, std::memory_order_relaxed);', SOURCE)
        self.assertIn('return padPlayhead[size_t(auditionPad)].load', SOURCE)
    def test_main_waveform_follows_current_audition_pad(self):
        self.assertIn('const float playback = manualChopMode.load() ? chopPlaybackPosition()', SOURCE)

    def test_resuming_last_slice_auditions_its_own_tune(self):
        branch = SOURCE.split('const bool resumeCapture =', 1)[1].split('} else if (!recording.load() && physical == assigned', 1)[0]
        self.assertIn('manualChopRunning.store(resumeCapture);', branch)
        self.assertIn('stagedChopTune(source, unsigned(physical), 0)', branch)
        self.assertIn('requestChopPreview(source, manualSourceSample, first, last, pitch + fine / 100.0, reverse', branch)
        self.assertNotIn('trigger[', branch)
        self.assertIn('float position = chopPlaybackPosition();', SOURCE)

    def test_audio_thread_publishes_audition_position(self):
        self.assertIn('padPlayhead[pad].store(position, std::memory_order_relaxed);', SOURCE)
