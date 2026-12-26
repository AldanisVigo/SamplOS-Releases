import pathlib
import unittest
from opensampl_source import read_app_sources

CPP = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class MixerVisualConsistency(unittest.TestCase):
    def test_shared_mute_solo_indicators(self):
        self.assertIn('const auto drawMixerStatus =', CPP)
        self.assertIn('drawMixerStatus(x, 214, muted, isSolo);', CPP)
        self.assertIn('drawMixerStatus(x, 214, ch.muted.load(), solo[size_t(p)].load());', CPP)

    def test_arranger_meter_height_is_bounded(self):
        self.assertIn('constexpr int meterTop = 103, meterBottom = 195;', CPP)
        self.assertIn('drawChannelMeters(x, meterTop, meterBottom, l, r, muted, 128 + ch);', CPP)
        self.assertNotIn('int(94*std::clamp(l,0.f,1.f))', CPP)

    def test_redundant_arranger_shortcut_removed(self):
        self.assertNotIn('K1 VOL K2 PAN WHEEL TRACK B2 MUTE B3 SOLO', CPP)
