import pathlib
import unittest
from opensampl_source import read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
ROUTING = (ROOT / 'src/opensampl/arranger_routing.h').read_text()


class ArrangerFxHardwareSelection(unittest.TestCase):
    def test_track_and_master_k3_selection_update_bypass(self):
        self.assertIn("selectArrangerInsert(arrangerChannelFxType[ch][fx], arrangerChannelFxBypass[ch][fx], arrangerChannelFxMix[ch][fx], type)", SOURCE)

    def test_input_k3_selection_update_bypass(self):
        self.assertIn("selectArrangerInsert(arrangerInputFxType[fx], arrangerInputFxBypass[fx], arrangerInputFxMix[fx], type)", SOURCE)

    def test_insert_selection_updates_bypass_and_enables_wet_eq6(self):
        selection = SOURCE.split("void selectArrangerInsert(", 1)[1].split("float fxSaturate(", 1)[0]
        self.assertIn("type.load() != next && next == int(opensampl_input_fx::Type::Eq6)", selection)
        self.assertIn("mix.store(1.f)", selection)
        self.assertIn("bypass.store(next == 0)", selection)
        self.assertIn("type.store(next)", selection)

    def test_master_channel_uses_slot_32(self):
        self.assertIn('routing::fxIndex(channel)', SOURCE)
        self.assertIn('channel == 33 ? 32 : channel', ROUTING)

    def test_shared_catalog_used_for_input_fx_label(self):
        self.assertIn('opensampl_fx::arrangerEffectName(type)', SOURCE)

    def test_input_monitor_is_accessible_in_the_insert_editor(self):
        handler = SOURCE.split("// IN monitoring is available", 1)[1]
        handler = handler.split("if (is_button(event.input, SurfaceButton::TopLeft))", 1)[0]
        self.assertIn("inputChannel || !mixerInsertEditorOpen()", handler)
        self.assertIn("else if (shiftHeld.load()) arrangerRecordWet.store", handler)
        self.assertIn("else arrangerInputMonitor.store", handler)
        self.assertIn('"B3 MON ON" : "B3 MON OFF"', SOURCE)

    def test_eq6_knobs_edit_the_band_before_the_effect_selector(self):
        editor = SOURCE.split("// Dedicated insert editors own their knobs", 1)[1]
        editor = editor.split("// Hardware K1/K2", 1)[0]
        self.assertIn("opensampl_input_fx::Type::Eq6", editor)
        self.assertIn("arrangerEq6Params[input ? 33 : channel][fx][size_t(parameter)].store(value)", editor)
        self.assertIn('controls[2] = "K3 Q"', SOURCE)


if __name__ == '__main__':
    unittest.main()
