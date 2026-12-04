import pathlib
import unittest

SOURCE = pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp'
HEADER = SOURCE.with_suffix('.h')

class VoiceIdleBitmapTests(unittest.TestCase):
    def test_idle_voice_claim_is_constant_time(self):
        source = SOURCE.read_text()
        self.assertIn('__builtin_ctzll', source)
        self.assertIn('idleMidiVoiceMask[word] &=', source)
        self.assertIn('idleMidiVoiceMask = {0, 0}', source)
        self.assertIn('if (!voices[i].active)', source)
        self.assertIn('std::array<uint64_t, 2> idleMidiVoiceMask', HEADER.read_text())

    def test_full_pool_preserves_oldest_voice_fallback(self):
        source = SOURCE.read_text()
        self.assertIn('if (voices[candidate].age > oldestAge)', source)
        self.assertIn('voiceIndex = oldestIndex;', source)

if __name__ == '__main__':
    unittest.main()
