import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

TOOLS = (pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_sample_editing.cpp").read_text()

class SampleEditNavigation(unittest.TestCase):
    def test_chop_opens_chop_tab(self):
        handler = SOURCE.split('else if (is_button(event.input, SurfaceButton::Chop)) {', 1)[1]
        handler = handler.split('else if (is_button(event.input, SurfaceButton::Seq)) {', 1)[0]
        self.assertIn('int targetTab = 1;', handler)
        self.assertIn('targetTab = 0;', handler)
        self.assertIn('openSampleEditTool(targetTab);', handler)
        self.assertIn('editTab.store(tab);', TOOLS)
        self.assertIn('manualChopMode.store(mode == 0);', TOOLS)
        self.assertIn('manualSliceCount.store(0);', TOOLS)
    def test_loop_opens_loop_tab(self):
        self.assertIn('is_button(event.input, SurfaceButton::Loop)) {', SOURCE)
        self.assertIn('else { page.store(1); editTab.store(8); editControl.store(0); }', SOURCE)
    def test_pad_playback_mode_is_editable(self):
        self.assertIn('const bool mode = delta > 0;', SOURCE)
        self.assertIn('sl.gated.exchange(mode) != mode', SOURCE)
        self.assertIn('captureSoundKitPad(activePattern.load(std::memory_order_relaxed), unsigned(pad));', SOURCE)
        self.assertIn('slot.gated.load()?"PAD HOLD":"ONE SHOT"', SOURCE)
    def test_tab_indices(self):
        self.assertIn('"TRIM","CHOP","PAD","TUNE","ENV","EQ","LFO","STRETCH","LOOP"', SOURCE)

if __name__ == "__main__": unittest.main()
