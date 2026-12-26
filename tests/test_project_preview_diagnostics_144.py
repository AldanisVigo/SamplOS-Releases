from pathlib import Path
import unittest
APP_DIR = Path(__file__).resolve().parents[1] / 'src/opensampl'
PREVIEW = (APP_DIR / 'opensampl_project_preview.cpp').read_text()
SESSION = (APP_DIR / 'opensampl_project_session.cpp').read_text()
class TestPreviewDiagnostics(unittest.TestCase):
    def test_error_file_and_cleanup(self):
        body = PREVIEW.split('bool OpenSamplApp::renderProjectPreview(', 1)[1]
        self.assertIn('.preview-error.txt',body)
        self.assertIn('cannot decode clip',body)
        self.assertIn('cannot replace destination WAV',body)
        self.assertIn('deleteFile();\n    return true;',body)
    def test_save_selects_saved_project(self):
        body = SESSION.split('void OpenSamplApp::finishProjectSave(', 1)[1]
        self.assertIn('projectCurrentFile',body)
        self.assertIn('projectIndex.store(int(i))',body)
        self.assertIn('requestFilePreview(wav)',body)
if __name__=='__main__': unittest.main()
