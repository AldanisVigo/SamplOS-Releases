"""Regression: saved sequence insert slots are processed in one ordered traversal."""
import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp'

class SequenceInsertOrderTest(unittest.TestCase):
    def test_sequence_fx_share_one_slot_traversal(self):
        text = read_app_sources(SOURCE)
        start = text.index('uint8_t pendingInserts = voice.insertKit')
        end = text.index('float channelL = voiceL', start)
        chain = text[start:end]
        self.assertIn('saved.type >= 15 && saved.type <= 17', text[:start])
        self.assertIn('voice.sequenceInsertMask : voiceInsertMask[pad]', chain)
        self.assertIn('else if (saved && (type == 11 || type == 12 || type == 15', chain)
        self.assertEqual(chain.count('while (pendingInserts != 0)'), 1)
        self.assertNotIn('for (size_t fx=0; fx<4; ++fx)', chain)
        self.assertIn('opensampl_fx::processTimeFx(type == 14, voiceL, voiceR', chain)

if __name__ == '__main__':
    unittest.main()
