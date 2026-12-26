import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
SAVE = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_save.cpp').read_text()
LOAD = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_load.cpp').read_text()
HEADER = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.h').read_text()

class FlexerRecordingTakeTests(unittest.TestCase):
    def test_seq_record_arms_without_creating_a_long_take(self):
        start = SOURCE.index('if (flexerOpen.load() && event.input.kind == SurfaceInput::Kind::Button &&')
        end = SOURCE.index('// Flexer owns the physical fader', start)
        handler = SOURCE[start:end]
        self.assertNotIn('flexerTakes.push_back({tick, tick + 1})', handler)
        self.assertIn('flexerActiveRecordingPad = -1', handler)
        self.assertIn('recording.store(start, std::memory_order_release)', handler)
        self.assertIn('flexerPerformanceRecording = start', handler)

    def test_arranger_shows_empty_take_and_event_markers(self):
        self.assertRegex(SOURCE, r'const bool showFlexerLane = !flexerTakes.empty\(\) \|\| !flexerEvents.empty\(\) \|\|\s+flexerPerformanceRecording')
        self.assertIn('for (const auto& take : flexerTakes)', SOURCE)
        self.assertIn('for (const auto& event : flexerEvents)', SOURCE)

    def test_persistence_of_takes_and_events(self):
        self.assertIn('FLEXER_TAKES_V1', SAVE)
        self.assertIn('flexerTakes = std::move(loadedFlexerTakes)', LOAD)
        self.assertIn('std::vector<FlexerTake> flexerTakes', HEADER)

    def test_recording_feedback(self):
        self.assertIn('(flexerPerformanceRecording ? "  |  REC" : "")', SOURCE)
        self.assertIn('g.drawFittedText(status, 8, 3, w-16, 19', SOURCE)
        self.assertIn('flexerTakes.back().end = std::max(flexerTakes.back().end, tick + 1)', SOURCE)

if __name__ == '__main__':
    unittest.main()
