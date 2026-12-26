import pathlib
import unittest
from opensampl_source import read_app_sources

SRC = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
LOAD = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_load.cpp').read_text()

class ProjectOpenVisible171(unittest.TestCase):
    def test_confirm_uses_locked_target_not_browser_index(self):
        start = SRC.index('if (page.load() == 4 && projectLoadConfirm.load())')
        end = SRC.index('if (!projectLoading.load()', start)
        section = SRC[start:end]
        self.assertIn('SurfaceButton::TopMiddle', section)
        self.assertNotIn('SurfaceButton::WheelPush', section)
        self.assertIn('performProjectReplacement(ProjectReplacement::Open)', section)
        replacement = SRC.split('void OpenSamplApp::performProjectReplacement(', 1)[1].split('\n}', 1)[0]
        self.assertIn('loadRequested.store(true, std::memory_order_release)', replacement)
        self.assertNotIn('projectSelectedFile()', replacement)
        self.assertNotIn('projectSelectedFile()', section)
        self.assertIn('const auto target = projectLoadTarget;', SRC)

    def test_success_shows_restored_session(self):
        section = SRC[SRC.index('if (loadRequested.exchange(false)) {'):]
        self.assertIn('loadProjectFile(target)', section[:1500])
        self.assertIn('projectCurrentFile = target;', section[:1500])
        self.assertIn('page.store(7);', section[:1500])
        self.assertIn('notice.store(3);', section[:1500])

    def test_missing_sample_is_logged_without_clearing_session(self):
        self.assertIn('project sample missing or outside allowed roots', LOAD)
        self.assertIn('project sample decode failed', LOAD)
        self.assertLess(LOAD.index('project sample decode failed'), LOAD.index('playing.store(false);', LOAD.index('project sample decode failed')))

if __name__ == '__main__': unittest.main()
