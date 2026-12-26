from pathlib import Path
import unittest
from opensampl_source import read_app_sources
ROOT = Path(__file__).resolve().parents[1]
class LiveCallbackContract(unittest.TestCase):
    def test_exclusive_render_before_legacy_processing(self):
        src = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
        start = src.index('void OpenSamplApp::render(')
        branch = src.index('arrangementBridge.renderExclusiveInt32(output.data(), audio_frames);', start)
        legacy = src.index('const unsigned requestedStop', start)
        self.assertLess(branch, legacy)
        self.assertIn('return;', src[branch:legacy])
    def test_disabled_by_default(self):
        header = (ROOT / 'src/opensampl/opensampl_app.h').read_text()
        self.assertIn('typedArrangementEnabled {false}', header)
if __name__ == '__main__': unittest.main()
