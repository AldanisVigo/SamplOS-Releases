"""Source-level regression guards for project preview save integration."""
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[1]
SAVE = (ROOT / 'src/opensampl/opensampl_project_save.cpp').read_text()
PREVIEW = (ROOT / 'src/opensampl/opensampl_project_preview.cpp').read_text()
SESSION = (ROOT / 'src/opensampl/opensampl_project_session.cpp').read_text()

class PreviewSaveIntegration(unittest.TestCase):
    def test_save_invokes_bounce_after_atomic_project_commit(self):
        body = SAVE.split('bool OpenSamplApp::saveProject(bool recovery, bool collect)', 1)[1]
        self.assertLess(body.index('temp.replaceFileIn(target)'), body.index('renderProjectPreview(target)'))
    def test_preview_wav_is_sibling_and_atomically_replaced(self):
        body = PREVIEW.split('bool OpenSamplApp::renderProjectPreview(', 1)[1]
        for expected in ('getFileNameWithoutExtension()+".wav"', 'temp.replaceFileIn(wav)', 'mixer.render(arrangement', 'fx->size()', 'TransportCommandType::Stop', 'out.write("RIFF",4)', 'out.write("data",4)'):
            self.assertIn(expected, body)
    def test_failure_reported_separately_from_project_write(self):
        self.assertIn('projectPreviewRenderFailed.store(true)', SAVE)
        self.assertIn('saved && !projectPreviewRenderFailed.load()', SESSION)

if __name__ == '__main__': unittest.main()
