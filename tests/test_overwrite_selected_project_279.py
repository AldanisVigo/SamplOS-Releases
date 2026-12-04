import pathlib
import unittest

SOURCE = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()

class OverwriteSelectedProjectTests(unittest.TestCase):
    def test_b3_targets_selected_project(self):
        start = SOURCE.index('else if (page.load() == 4 && is_button(event.input, SurfaceButton::TopRight))')
        end = SOURCE.index('// Projects: the physical ERASE', start)
        handler = SOURCE[start:end]
        self.assertIn('const auto selected = projectSelectedFile();', handler)
        self.assertIn('isWritableProjectFile(selected) ? selected : projectCurrentFile', handler)
        self.assertIn('projectOverwriteTarget = target;', handler)
        self.assertNotIn('projectOverwriteTarget = projectCurrentFile;', handler)
    def test_overwrite_checks_target_and_confirmation(self):
        self.assertIn('projectOverwriteConfirm.store(true);', SOURCE)
        self.assertIn('projectOverwriteRequested.store(true);', SOURCE)
        self.assertIn('target = overwrite ? projectOverwriteTarget', SOURCE)
        self.assertIn('overwrite && !isWritableProjectFile(target)', SOURCE)
        self.assertIn('file.hasFileExtension("osampl;osproj")', SOURCE)
    def test_save_as_remains_separate(self):
        self.assertIn('SHIFT+B3 = Save As', SOURCE)
        self.assertIn('projectOverwriteRequested.store(false);', SOURCE)

if __name__ == '__main__': unittest.main()
