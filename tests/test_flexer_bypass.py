from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")
LOAD = (Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_project_load.cpp").read_text()
SAVE = (Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_project_save.cpp").read_text()


class FlexerBypass(unittest.TestCase):
    def test_bypass_gates_the_wet_output_and_keeps_playback_events(self):
        self.assertIn("const float wet = flexerBypassMix *", SOURCE)
        service = SOURCE.split("// Replay recorded Flexer performance", 1)[1]
        replay = service.split("// Record the held fader value", 1)[0]
        self.assertNotIn("flexerBypassed", replay)

    def test_bypass_restores_from_an_optional_project_setting(self):
        self.assertIn("int loadedFlexerBypass = 0;", LOAD)
        self.assertIn('if (flexerBypassed.load()) out << "FLEXER_BYPASS_V1 1', SAVE)
        self.assertIn("flexerBypassed.store(loadedFlexerBypass != 0", LOAD)

    def test_top_legend_exposes_the_current_bypass_action(self):
        self.assertIn('bypassed ? "B2 ENABLE" : "B2 BYPASS"', SOURCE)
        self.assertIn('"K1 STEP", "K2 VALUE", "WHEEL STEP"', SOURCE)
