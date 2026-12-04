import pathlib
import unittest

SRC = (pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp").read_text()

class ProjectEncoderOpen(unittest.TestCase):
    def test_encoder_push_prompts_before_loading_a_project(self):
        start = SRC.index("// Projects use one dispatcher")
        end = SRC.index("// Manual Chop clear", start)
        section = SRC[start:end]
        self.assertIn('SurfaceButton::WheelPush', section)
        self.assertIn('if (selected.isDirectory())', section)
        self.assertIn('projectEnter()', section)
        self.assertIn('projectLoadTarget = selected;', section)
        self.assertIn('confirmProjectReplacement(ProjectReplacement::Open);', section)
        confirmation = SRC.split('void OpenSamplApp::confirmProjectReplacement(', 1)[1].split('\n}', 1)[0]
        self.assertIn('projectHasUnsavedChanges()', confirmation)
        self.assertIn('projectLoadConfirm.store(true);', confirmation)
        self.assertNotIn('loadRequested.store(true', section)

if __name__ == "__main__": unittest.main()
