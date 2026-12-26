"""Checkpoint 131: browser auto-audition starts enabled; K1 remains adjustable."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

ROOT = Path(__file__).resolve().parents[1]
HEADER = (ROOT / 'src/opensampl/opensampl_app.h').read_text()
SOURCE = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')

class BrowserPreviewDefault(unittest.TestCase):
    def test_preview_enabled_at_startup(self):
        self.assertIn('std::atomic<bool> browserAutoPreview {true};', HEADER)

    def test_k1_still_controls_preview(self):
        self.assertIn('const bool enabled = event.input.value >= 64;', SOURCE)
        self.assertIn('browserAutoPreview.exchange(enabled)', SOURCE)

    def test_scrolling_still_triggers_preview(self):
        self.assertIn('browserAutoPreview.load(std::memory_order_relaxed)', SOURCE)

if __name__ == '__main__':
    unittest.main()
