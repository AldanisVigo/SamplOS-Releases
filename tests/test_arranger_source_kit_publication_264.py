"""Regression for independent sequence kits sharing a sounding MIDI pitch."""
import pathlib
import re
import unittest
from opensampl_source import read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]
APP = read_app_sources(ROOT / "src/opensampl/opensampl_app.cpp")
RENDERER = (ROOT / "src/opensampl/arrangement_drum_renderer.h").read_text()


class ArrangerSourceKitPublication(unittest.TestCase):
    def test_global_pitch_conflict_does_not_abort_source_publication(self):
        body = APP.split("void OpenSamplApp::publishTypedDrumKit()", 1)[1].split("void OpenSamplApp::audioPlaybackWorker()", 1)[0]
        self.assertNotIn("if (!mapping.ok) return", body)
        self.assertRegex(body, r"if \(mapping\.ok\) \{\s*auto kit=.*?buildPadKit")
        self.assertIn("arrangementBridge.publishSourceDrumKit(std::move(sourceKit))", body)

    def test_mapping_is_keyed_by_sequence_track_and_pad(self):
        body = APP.split("void OpenSamplApp::publishTypedDrumKit()", 1)[1].split("void OpenSamplApp::audioPlaybackWorker()", 1)[0]
        self.assertIn("std::make_tuple(note.pattern,track,note.lane)", body)
        self.assertIn("sequenceKits[size_t(pattern)]", body)
        self.assertIn("(*sourceKit)[{pattern,track,padLane}]", body)

    def test_renderer_does_not_fallback_to_global_on_missing_source(self):
        self.assertIn("!publishedSourceKits || !e.source", RENDERER)
        self.assertIn("publishedSourceKits->find({pattern,e.trackId,e.sourcePad >= 0 ? e.sourcePad : e.pitch})", RENDERER)

if __name__ == "__main__":
    unittest.main()
