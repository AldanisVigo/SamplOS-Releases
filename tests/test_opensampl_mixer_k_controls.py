import pathlib
import unittest
from opensampl_source import read_app_sources

CPP = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class MixerKControls(unittest.TestCase):
    def test_absolute_k1_k2_mapping(self):
        self.assertIn("SurfaceControl::K1", CPP)
        self.assertIn("SurfaceControl::K2", CPP)
        self.assertIn("opensampl_fader::gain(float(event.input.value) / 127.f)", CPP)
        self.assertIn("(float(event.input.value) - 63.5f) / 63.5f", CPP)
        self.assertIn("page.load() == 3 && !event.syncing", CPP)

    def test_mixer_labels(self):
        # The shared six-control legend replaces the old duplicate mixer rows.
        self.assertIn('controls[0] = fx ? "K1 -" : "K1 VOL"', CPP)
        self.assertIn('controls[1] = fx ? "K2 MIX" : "K2 PAN"', CPP)
        self.assertIn('controls[0] = mixerInserts.load() ? "" : "K1 VOL"', CPP)
        self.assertIn('constexpr int meterTop = 82, meterBottom = 195', CPP)
        self.assertIn('if (pg == 7 || pg == 4 || pg == 3) return;', CPP)
        self.assertNotIn('K1 VOL K2 PAN WHEEL TRACK B2 MUTE B3 SOLO', CPP)
