import pathlib
import unittest
from opensampl_source import read_app_sources
CPP = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")
class ClipMeterTest(unittest.TestCase):
    def test_both_mixers_share_renderer(self):
        self.assertIn('drawChannelMeters(x, meterTop, meterBottom, l, r, muted, 128 + ch);', CPP)
        self.assertIn('drawChannelMeters(x, meterTop, meterBottom, l, r, muted, p);', CPP)
    def test_peak_hold_and_bands(self):
        self.assertIn('peak >= 1.0f', CPP)
        self.assertIn('now + 3000u', CPP)
        self.assertIn('band(greenTop, bottom', CPP)
        self.assertIn('band(yellowTop, greenTop', CPP)
        self.assertIn('band(top, yellowTop', CPP)
