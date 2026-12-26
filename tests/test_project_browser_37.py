import pathlib, unittest
from opensampl_source import read_app_sources
CPP=read_app_sources(pathlib.Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_app.cpp')
SAVE=(pathlib.Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_project_save.cpp').read_text()
SESSION=(pathlib.Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_project_session.cpp').read_text()
HEADER=(pathlib.Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_app.h').read_text()
class ProjectBrowser37(unittest.TestCase):
    def test_unlimited_named_format(self):
        self.assertNotIn('projectSlot', CPP+HEADER)
        self.assertIn('stem + ".osampl"', SAVE)
        self.assertIn('while (target.existsAsFile()', SAVE)
    def test_legacy_import_preserves_source(self):
        self.assertIn('file.hasFileExtension("osproj")', SESSION)
        self.assertIn('if (!loadProjectFile(file)) return false', SESSION)
        self.assertIn('if (!saveProject()) return false', SESSION)
    def test_project_navigation(self):
        for token in ('scanProjects()', 'projectEnter()', 'projectBack()', 'projectNameDraft', 'projectIndex'):
            self.assertIn(token, CPP)
    def test_preview_companion_only(self):
        self.assertIn('projectPreviewAvailable()', CPP)
        self.assertIn('getFileNameWithoutExtension()+".wav"', CPP)
if __name__=='__main__': unittest.main()
