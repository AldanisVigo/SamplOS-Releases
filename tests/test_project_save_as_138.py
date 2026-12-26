import pathlib
import unittest
from opensampl_source import read_app_sources
SRC=read_app_sources(pathlib.Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_app.cpp')
class ProjectSaveAsTests(unittest.TestCase):
    def test_shift_b3_enters_name_editor(self):
        self.assertIn('else if (shiftHeld.load()) {\n            // SHIFT+B3 = Save As.', SRC)
        self.assertIn('projectCurrentFile.getFileNameWithoutExtension()', SRC)
    def test_b3_confirms_overwrite(self):
        self.assertIn('projectOverwriteTarget = target;\n                projectOverwriteConfirm.store(true);', SRC)
    def test_save_as_does_not_overwrite(self):
        self.assertIn('projectOverwriteRequested.store(false);\n            saveRequested.store(true);', SRC)
    def test_softkey_label(self):
        self.assertIn('shifted[5] = "SAVE AS";', SRC)
