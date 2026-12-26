import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class FlexerTrack32Regression(unittest.TestCase):
    def test_regular_tracks_are_not_capped_at_eight(self):
        self.assertIn('playlistTrack.load() == timelineTrackCount - 1', SOURCE)
        self.assertIn('auto rows = arrangerTimelineRows();', SOURCE)
        self.assertIn('std::clamp(index + trackStep, 0, int(rows.size()) - 1)', SOURCE)
        track_order = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_track_order.cpp').read_text()
        self.assertIn('track < timelineTrackCount', track_order)
    def test_deletion_targets_selected_take(self):
        self.assertEqual(SOURCE.count('const auto selected = flexerTakes[size_t(flexerSelectedTake)]'), 3)
        self.assertIn('flexerTakes.erase(flexerTakes.begin() + flexerSelectedTake)', SOURCE)
        self.assertNotIn('return take.start / 4096 == cursor / 4096;', SOURCE)
    def test_flexer_wheel_selects_takes(self):
        self.assertIn('else if (flexerLaneSelected) {\n            // + / - browse', SOURCE)
        self.assertIn('int(takeIndex) == flexerSelectedTake', SOURCE)
    def test_lane_stays_drawn_when_selected(self):
        self.assertIn('flexerPerformanceRecording || flexerLaneSelected;', SOURCE)
        self.assertIn('if (showFlexerLane) {\n            const int laneY', SOURCE)
    def test_clip_display_uses_actual_end(self):
        self.assertIn('const int64_t displayEnd = std::max(take.end, take.start + 1);', SOURCE)

if __name__ == '__main__': unittest.main()
