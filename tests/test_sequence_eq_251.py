import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
CPP = (ROOT / 'src/opensampl/opensampl_app.cpp').read_text()
HDR = (ROOT / 'src/opensampl/opensampl_app.h').read_text()

class SequenceEq251(unittest.TestCase):
    def test_voice_owns_eq(self):
        self.assertIn('std::array<float,3> sequenceEqGains', HDR)
        self.assertIn('voice.sequenceEqGains = {', CPP)
        self.assertIn('const auto& gains = sound ? voice.sequenceEqGains : voiceEqGains[pad];', CPP)

    def test_no_shared_pad_cache_write_for_sequence(self):
        block = CPP.split('// Dedicated per-pad three-band EQ', 1)[1].split('voiceL = voice.eqLpL * gl', 1)[0]
        self.assertIn('if (!sound && !voiceEqReady[pad])', block)
        self.assertNotIn('if (sound || !voiceEqReady[pad])', block)
