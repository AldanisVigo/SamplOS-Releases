import unittest
from pathlib import Path
from opensampl_source import read_app_sources
CPP=read_app_sources(Path(__file__).resolve().parents[1]/"src/opensampl/opensampl_app.cpp")
SESSION=(Path(__file__).resolve().parents[1]/"src/opensampl/opensampl_project_session.cpp").read_text()
class ProjectDelete273(unittest.TestCase):
    def test_erase_opens_confirmation_for_selected_file(self):
        self.assertIn('page.load() == 4 && is_button(event.input, SurfaceButton::Erase)', CPP)
        self.assertIn('projectDeleteTarget = selected;', CPP)
        self.assertIn('projectDeleteConfirm.store(true);', CPP)
        self.assertIn('ERASE: DELETE', CPP)
    def test_only_confirmed_target_is_deleted(self):
        self.assertIn('const juce::File target = projectDeleteTarget;', SESSION)
        self.assertIn('if (!target.deleteFile()) return false;', SESSION)
        self.assertIn('projectDeleteRequested.exchange(false)', CPP)
if __name__=="__main__": unittest.main()
