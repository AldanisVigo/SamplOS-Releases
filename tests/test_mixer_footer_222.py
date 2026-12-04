import pathlib
import unittest

SRC = (pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp").read_text()

class MixerFooterTests(unittest.TestCase):
    def test_entire_mixer_page_skips_legacy_footer(self):
        self.assertIn("if (pg == 7 || pg == 4 || pg == 3) return;", SRC)

    def test_arranger_mixer_uses_top_soft_key_legend(self):
        self.assertIn('if (arrangerMixerOpen.load() || instrumentInsertsVisible()) {', SRC)
        self.assertIn('controls[3] = "B1 BACK";', SRC)
        self.assertIn('controls[4] = fx ? "B2 -" : "B2 MUTE";', SRC)
