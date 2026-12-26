"""Regression guards for child automation lanes without obscuring MIDI/audio clips."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')


class InsertAutomationPreviewTests(unittest.TestCase):
    def test_lanes_are_keyed_by_insert_slot_and_parameter(self):
        self.assertIn('std::vector<std::pair<int,int>> automationKeys;', SOURCE)
        self.assertIn('const std::pair<int,int> key{region.slot,region.parameter};', SOURCE)
        self.assertIn('region.channel != track || region.slot != key.first ||', SOURCE)
        self.assertIn('region.parameter != key.second', SOURCE)

    def test_curve_points_follow_timeline(self):
        self.assertIn('for (const auto& point : insertAutomationPoints)', SOURCE)
        self.assertIn('point.tick < region.start', SOURCE)
        self.assertIn('curve.lineTo(px,py);', SOURCE)

    def test_parent_clips_render_before_child_lanes(self):
        start = SOURCE.index('// Automation is NOT a mixer track.')
        parent = SOURCE.index('for (const auto& c:*arrangement)', start)
        children = SOURCE.index('// Separate automation child lanes.', parent)
        self.assertLess(parent, children)
        self.assertIn('const int parentHeight =', SOURCE[start:parent])
        self.assertIn('const int childY = y + parentHeight + lane*childHeight;', SOURCE[children:])


if __name__ == '__main__':
    unittest.main()
