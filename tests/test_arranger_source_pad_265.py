"""Regression: same MIDI pitch can address different pad lanes per sequence."""
import pathlib
import unittest
from opensampl_source import read_app_sources
ROOT = pathlib.Path(__file__).resolve().parents[1] / "src/opensampl"
class SourcePadRouting(unittest.TestCase):
    def test_lane_survives_extraction_and_schedule(self):
        extract = (ROOT / "arrangement_midi_extract.h").read_text()
        schedule = (ROOT / "arrangement_scheduler.h").read_text()
        self.assertIn("note.sourcePad=legacy.lane", extract)
        self.assertIn("e.sourcePad=note.sourcePad", schedule)
    def test_lookup_uses_lane_and_sequence_not_only_pitch(self):
        app = read_app_sources(ROOT / "opensampl_app.cpp")
        renderer = (ROOT / "arrangement_drum_renderer.h").read_text()
        self.assertIn("std::make_tuple(note.pattern,track,note.lane)", app)
        self.assertIn("sequenceKits[size_t(pattern)]", app)
        self.assertIn("e.sourcePad >= 0 ? e.sourcePad : e.pitch", renderer)
        self.assertNotIn("ambiguous mapping; retain last snapshot", app)
if __name__ == "__main__": unittest.main()
