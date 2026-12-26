import pathlib
import unittest
from opensampl_source import read_app_header, read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]

class SequenceEq6Isolation(unittest.TestCase):
    def test_voice_owned_eq6_memory(self):
        header = read_app_header(ROOT / 'src/opensampl/opensampl_app.h')
        self.assertIn('postEq6State', header)

    def test_sequence_snapshot_drives_eq6(self):
        source = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
        self.assertIn('eq6Coefficients(saved.eq, band, float(audio_rate))', source)
        self.assertIn('saved->prepared->eq[band]', source)
        self.assertIn('voice.postEq6State[fx][band]', source)
        self.assertIn('saved.type == 15', source)

if __name__ == '__main__':
    unittest.main()
