"""Regression checks for the named-project manager replacing eight fixed slots."""
import pathlib
import unittest
from opensampl_source import read_app_sources

ROOT = pathlib.Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
SAVE = (ROOT / 'src/opensampl/opensampl_project_save.cpp').read_text()
SESSION = (ROOT / 'src/opensampl/opensampl_project_session.cpp').read_text()
HEADER = (ROOT / 'src/opensampl/opensampl_app.h').read_text()


class ProjectManagerTests(unittest.TestCase):
    def test_no_fixed_slot_limit(self):
        self.assertNotIn('projectSlot', CPP + HEADER)
        self.assertIn('scanProjects()', CPP)
        self.assertIn('projectIndex', CPP + HEADER)

    def test_named_project_save_is_atomic_and_non_overwriting(self):
        self.assertIn('stem + ".osampl"', SAVE)
        self.assertIn('while (target.existsAsFile()', SAVE)
        self.assertIn('target.getFileName() + ".tmp"', SAVE)
        self.assertIn('temp.replaceFileIn(target)', SAVE)

    def test_browser_and_legacy_load(self):
        self.assertIn('projectEnter()', CPP)
        self.assertIn('projectBack()', CPP)
        self.assertIn('file.hasFileExtension("osproj")', SESSION)
        self.assertIn('if (!loadProjectFile(file)) return false', SESSION)
        self.assertIn('if (!saveProject()) return false', SESSION)
        self.assertIn('projectNameDraft', CPP + HEADER)


if __name__ == '__main__':
    unittest.main()
