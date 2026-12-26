from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class BrowserPreviewUiTests(unittest.TestCase):
    def test_browser_control_legend(self):
        self.assertIn('"K1 PREV ON" : "K1 PREV OFF"', SOURCE)
        self.assertIn('controls[2] = "K3 PREV VOL"', SOURCE)
        self.assertIn('"AUTO AUDITION"', SOURCE)
        self.assertIn('"PAD 8 ORIGINAL', SOURCE)
    def test_browser_actions(self):
        self.assertIn('browserAutoPreview.exchange(enabled)', SOURCE)
        self.assertIn('is_control(event.input, SurfaceControl::K3)', SOURCE)
        self.assertIn('browserAutoPreview.load(std::memory_order_relaxed)', SOURCE)
        self.assertIn('browserSelectedAudio()', SOURCE)

if __name__ == '__main__': unittest.main()
