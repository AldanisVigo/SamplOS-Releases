from pathlib import Path
import unittest
from opensampl_source import read_app_sources
ROOT = Path(__file__).resolve().parents[1]
class LiveCallbackContract(unittest.TestCase):
    def test_exclusive_render_before_legacy_processing(self):
        src = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
        callback = src.split('void OpenSamplApp::render(', 1)[1]
        branch = callback.index('renderTypedArrangement(output,')
        legacy = callback.index('beginLegacyTransport();')
        self.assertLess(branch, legacy)
        self.assertIn('return;', callback[branch:legacy])
        typed = (ROOT / 'src/opensampl/opensampl_audio_arrangement.cpp').read_text()
        self.assertIn('arrangementBridge.renderExclusiveInt32(output.data(), audio_frames);', typed)
    def test_disabled_by_default(self):
        header = (ROOT / 'src/opensampl/opensampl_app.h').read_text()
        self.assertIn('typedArrangementEnabled {false}', header)
if __name__ == '__main__': unittest.main()
