import pathlib
import unittest
from opensampl_source import read_app_sources

SRC = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class ShortcutTests(unittest.TestCase):
    def test_shifted_pad_navigation(self):
        for phrase in ("case 11: // SHIFT+SONG",
                       "timeCorrectPattern = pattern;",
                       "else { page.store(1); editTab.store(7)",
                       "scanProjects(); page.store(4)"):
            self.assertIn(phrase, SRC)
    def test_pad_15_toggles_arranger_stretch(self):
        handler = SRC.split("case 11: // SHIFT+SONG", 1)[1].split("case 14:", 1)[1].split("case 15:", 1)[0]
        self.assertIn("if (page.load() == 7) arrangerStretchTool = !arrangerStretchTool;", handler)
        self.assertIn("else { page.store(1); editTab.store(7);", handler)

    def test_pad_13_uses_the_current_editor(self):
        handler = SRC.split("case 11: // SHIFT+SONG", 1)[1].split("case 13:", 1)[0]
        self.assertIn("if (page.load() == 0) trimSelectedSample()", handler)
        self.assertIn("arrangerCutTool = !arrangerCutTool", handler)
        self.assertIn("gridMode.load() ? gridDrawTool", handler)
        self.assertIn("else { page.store(1); editTab.store(0);", handler)

    def test_mixer_and_fx_routing(self):
        self.assertIn('is_button(event.input, SurfaceButton::PadFx))', SRC)
        self.assertIn('if (shiftHeld.load() && !(page.load()==4 && projectNaming.load())) { page.store(3); mixerTab.store(1); mixerInserts.store(false)', SRC)
        self.assertIn('page.load()==4 && projectNaming.load()', SRC)
    def test_mute_leds(self):
        self.assertIn('slots[index].muted.load() ? Rgb {127, 0, 0} : Rgb {0, 0, 110}', SRC)
    def test_arranger_label(self):
        self.assertIn('"ARRANGER"', SRC)
