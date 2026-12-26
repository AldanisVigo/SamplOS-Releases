import pathlib
import unittest
from opensampl_source import read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')

class MainPlayheadContract(unittest.TestCase):
    def test_main_encoder_seeks(self):
        self.assertIn('const int next = std::clamp(currentStep.load() + delta, 0, steps - 1);', SOURCE)
        self.assertIn('midiTick.store(next * 256', SOURCE)
    def test_audio_capture_blocks_seek(self):
        self.assertIn('if (captureState.load(std::memory_order_acquire) != 0) return;', SOURCE)
    def test_main_progress_bar(self):
        self.assertIn('if (pg == 0 || pg == 9) {\n        const int pattern = std::clamp(activePattern.load(), 0, 127);\n        const int totalMicro', SOURCE)
        self.assertIn('g.fillRect(0, 29, 320, 3);', SOURCE)

if __name__ == '__main__': unittest.main()
