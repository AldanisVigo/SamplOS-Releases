import pathlib
import unittest
from opensampl_source import read_app_sources
SRC=read_app_sources(pathlib.Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_app.cpp')
class SaveDialogTests(unittest.TestCase):
    def test_existing_project_requests_confirmation(self):
        self.assertIn('projectOverwriteTarget = target;\n                projectOverwriteConfirm.store(true);',SRC)
        self.assertIn('if (projectOverwriteConfirm.exchange(false)) {\n            projectOverwriteRequested.store(true);\n            saveRequested.store(true);',SRC)
    def test_new_project_opens_name_editor(self):
        self.assertIn('beginProjectNameEditing({});',SRC)
    def test_rescan_preserves_selection(self):
        self.assertIn('const auto previous = projectSelectedFile();',SRC)
        self.assertIn('if ((*updated)[i] == previous) { restored = int(i); break; }',SRC)
        self.assertIn('projectIndex.store(restored);',SRC)
