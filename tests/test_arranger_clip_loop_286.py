import pathlib
import unittest
from opensampl_source import read_app_header, read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]
SRC = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
HDR = read_app_header(ROOT / 'src/opensampl/opensampl_app.h')

class ClipLoop286(unittest.TestCase):
    def test_shift_b2_arms_loop_edit(self):
        self.assertIn('playlistLoopEditing.store(!playlistLoopEditing.load());', SRC)
        self.assertIn('std::atomic<bool> playlistLoopEditing {false}', HDR)
    def test_encoder_changes_selected_clip_loop_without_pad_changes(self):
        section = SRC.split('if (playlistLoopEditing.load()) {', 1)[1].split('if (arrangerLoopEditing.load())', 1)[0]
        self.assertIn('clip.loop = enable;', section)
        self.assertIn('playlist.update(selected, clip)', section)
        self.assertNotIn('slots[', section)
    def test_legend_reports_loop(self):
        self.assertIn('"S: LOOP EDIT" : "S: LOOP"', SRC)

if __name__ == '__main__': unittest.main()
