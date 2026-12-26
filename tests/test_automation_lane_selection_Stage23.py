import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class AutomationLaneSelectionStage23(unittest.TestCase):
    def test_wheel_push_prefers_automation_and_cycles(self):
        self.assertIn('std::vector<uint64_t> automationHits;', SOURCE)
        self.assertIn('selectedInsertAutomationClip = automationHits.front();', SOURCE)
        self.assertIn('selectedInsertAutomationClip = *std::next(current);', SOURCE)
        self.assertIn('if (selectedInsertAutomationClip) hit = 0;', SOURCE)
    def test_selected_child_lane_has_highlight(self):
        self.assertIn('const bool focusedLane = std::any_of(insertAutomationClips.begin()', SOURCE)
        self.assertIn('trackMuted ? 0xff26282b : focusedLane ? 0xff493665', SOURCE)

if __name__ == '__main__': unittest.main()
