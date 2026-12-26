"""Regression: Arranger track buses must not boot muted by zero gain."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

CPP = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
LOAD = (Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_load.cpp').read_text()


class ArrangerUnityGain(unittest.TestCase):
    def test_track_gains_start_at_unity(self):
        self.assertIn('for (auto& gain : arrangerGain) gain.store(1.0f, std::memory_order_relaxed);', CPP)

    def test_both_clip_types_share_gain(self):
        self.assertIn('voice.lastLeft = channelL * (gain * envelope)', CPP)
        self.assertIn('addClipBus(track, bus.l * gain', CPP)
        self.assertIn('addClipBus(track, voice.lastLeft, voice.lastRight)', CPP)
        self.assertIn('addClipBus(channel, l, r);', CPP)
        self.assertIn('arrangerGain[channel].load(std::memory_order_relaxed)', CPP)

    def test_mixer_control_and_project_restore_still_work(self):
        self.assertIn('setMixerAutomation(channel, Volume, opensampl_fader::gain(float(event.input.value) / 127.f) * .5f, true)', CPP)
        self.assertIn('arrangerGain[i].store(loadedMixer[i].gain)', LOAD)

if __name__ == '__main__':
    unittest.main()
