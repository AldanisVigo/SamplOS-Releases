"""Guard the Save/Save As dispatch against the missing-brace regression."""
import pathlib
import unittest

SOURCE = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()

class ProjectSaveHandlerBraces(unittest.TestCase):
    def test_overwrite_branch_closes_before_naming_branch(self):
        self.assertIn('''if (projectOverwriteConfirm.exchange(false)) {
            projectOverwriteRequested.store(true);
            saveRequested.store(true);
        } else if (projectNaming.load()) {''', SOURCE)

if __name__ == '__main__':
    unittest.main()
