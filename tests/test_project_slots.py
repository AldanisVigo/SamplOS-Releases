"""Regression checks for the named-project manager replacing eight fixed slots."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
CPP = (ROOT / 'src/opensampl/opensampl_app.cpp').read_text()
HEADER = (ROOT / 'src/opensampl/opensampl_app.h').read_text()


class ProjectManagerTests(unittest.TestCase):
    def test_no_fixed_slot_limit(self):
        self.assertNotIn('projectSlot', CPP + HEADER)
        self.assertIn('scanProjects()', CPP)
        self.assertIn('projectIndex', CPP + HEADER)

    def test_named_project_save_is_atomic_and_non_overwriting(self):
        self.assertIn('stem + ".osampl"', CPP)
        self.assertIn('while (target.existsAsFile()', CPP)
        self.assertIn('target.getFileName() + ".tmp"', CPP)
        self.assertIn('temp.replaceFileIn(target)', CPP)

    def test_browser_and_legacy_load(self):
        self.assertIn('projectEnter()', CPP)
        self.assertIn('projectBack()', CPP)
        self.assertIn('file.hasFileExtension("osproj")', CPP)
        self.assertIn('if (!loadProjectFile(file)) return false', CPP)
        self.assertIn('if (!saveProject()) return false', CPP)
        self.assertIn('projectNameDraft', CPP + HEADER)


if __name__ == '__main__':
    unittest.main()
