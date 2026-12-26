import json
import pathlib
import unittest
from opensampl_source import read_app_header, read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = read_app_sources(ROOT / "src/opensampl/opensampl_app.cpp")
LOAD = (ROOT / "src/opensampl/opensampl_project_load.cpp").read_text()
SAVE = (ROOT / "src/opensampl/opensampl_project_save.cpp").read_text()
HEADER = read_app_header(ROOT / "src/opensampl/opensampl_app.h")

class ProgressionChordPads(unittest.TestCase):
    def test_each_pad_triggers_one_chord_without_autoplay(self):
        block = SOURCE.split('} else if (mode == 5) {', 1)[1].split('} else if (mode == 6)', 1)[0]
        self.assertIn('const int slot = key % 8;', block)
        self.assertIn('chordRoot + intervals[tone]', block)
        self.assertIn('if (slot >= progression.count) return;', block)
        self.assertIn('tone < chord.count', block)
        self.assertIn('intervals[0] += 12;', block)
        self.assertNotIn('quarterFrames*double(chord)', block)
        self.assertIn('mode != 3 && mode != 4 && mode != 5', SOURCE)
    def test_genres_and_navigation(self):
        catalog = json.loads((ROOT / "data/opensampl-harmony.json").read_text())
        entries = catalog["progressions"]
        self.assertEqual(len(entries), 1219)
        self.assertEqual(len({tag for e in entries for tag in e["genres"]}), 16)
        self.assertEqual(max(len(ch["intervals"]) for e in entries for ch in e["chords"]), 6)
        self.assertIn('browseProgressions(delta)', SOURCE)
        self.assertIn('harmony::genres[progressionGenre.load()].count', SOURCE)
        self.assertIn('std::atomic<int> progressionIndex {0}', HEADER)

    def test_project_path_supports_saved_catalog_id_and_legacy_index(self):
        self.assertIn('out << "LEVELS_V2 "', SAVE)
        self.assertIn('savedProgression.id', SAVE)
        self.assertIn('marker == "LEVELS_V1"', LOAD)
        self.assertIn('progressionIndexForId(loadedGenre, loadedProgression)', LOAD)

    def test_labels_show_chords_and_alternate_voicings(self):
        self.assertIn('chord.reference', SOURCE)
        self.assertIn('chord.suffix', SOURCE)
        self.assertIn('if (i >= 8) value += " INV";', SOURCE)

if __name__ == "__main__": unittest.main()
