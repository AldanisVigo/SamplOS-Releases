"""Source-level regression guards for project preview save integration."""
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / 'src/opensampl/opensampl_app.cpp').read_text()

class PreviewSaveIntegration(unittest.TestCase):
    def test_save_invokes_bounce_after_atomic_project_commit(self):
        start = SOURCE.index('bool OpenSamplApp::saveProject(bool recovery, bool collect)')
        end = SOURCE.index('bool OpenSamplApp::resetEmptyProject()', start)
        body = SOURCE[start:end]
        self.assertLess(body.index('temp.replaceFileIn(target)'), body.index('renderProjectPreview(target)'))
    def test_preview_wav_is_sibling_and_atomically_replaced(self):
        start = SOURCE.index('bool OpenSamplApp::renderProjectPreview(')
        end = SOURCE.index('bool OpenSamplApp::saveProject(bool recovery, bool collect)', start)
        body = SOURCE[start:end]
        for expected in ('getFileNameWithoutExtension()+".wav"', 'temp.replaceFileIn(wav)', 'mixer.render(arrangement', 'fx->size()', 'TransportCommandType::Stop', 'out.write("RIFF",4)', 'out.write("data",4)'):
            self.assertIn(expected, body)
    def test_failure_reported_separately_from_project_write(self):
        self.assertIn('projectPreviewRenderFailed.store(true)', SOURCE)
        self.assertIn('saved && !projectPreviewRenderFailed.load()', SOURCE)

if __name__ == '__main__': unittest.main()
