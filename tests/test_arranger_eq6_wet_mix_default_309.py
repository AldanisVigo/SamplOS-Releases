"""Regression: new arranger track inserts must not start fully dry."""
import pathlib
import unittest
from opensampl_source import read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]

class ArrangerEq6WetMixDefault(unittest.TestCase):
    def test_arranger_insert_mix_is_initialized_to_full_wet(self):
        source = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
        self.assertIn('for (auto& channel : arrangerChannelFxMix)', source)
        self.assertIn('for (auto& mix : channel) mix.store(1.0f);', source)

    def test_eq6_coefficients_and_track_processor_are_connected(self):
        source = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
        self.assertIn('arrangerChannelFx[size_t(trackId)].processPrepared(left, right, float(audio_rate))', source)
        self.assertRegex(source, r'for \(auto& chain : arrangerChannelFx\) \{\s*chain\.updateEqCoefficients\(float\(audio_rate\)\);')
        self.assertIn('slot.eq6[k] = arrangerEq6Params[ch][fx][k].load', source)

    def test_project_saved_mix_remains_authoritative(self):
        source = (ROOT / 'src/opensampl/opensampl_project_load.cpp').read_text()
        self.assertIn('arrangerChannelFxMix[ch][fx].store(row.mix)', source)

if __name__ == '__main__':
    unittest.main()
