from pathlib import Path
import unittest
S=(Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_app.cpp').read_text()
class TestPreviewDiagnostics(unittest.TestCase):
    def test_error_file_and_cleanup(self):
        body=S.split('bool OpenSamplApp::renderProjectPreview(')[1].split('bool OpenSamplApp::saveProject(bool recovery, bool collect)')[0]
        self.assertIn('.preview-error.txt',body)
        self.assertIn('cannot decode clip',body)
        self.assertIn('cannot replace destination WAV',body)
        self.assertIn('deleteFile();\n    return true;',body)
    def test_save_selects_saved_project(self):
        body=S.split('void OpenSamplApp::finishProjectSave(')[1].split('void OpenSamplApp::serviceMixExport()')[0]
        self.assertIn('projectCurrentFile',body)
        self.assertIn('projectIndex.store(int(i))',body)
        self.assertIn('requestFilePreview(wav)',body)
if __name__=='__main__': unittest.main()
