from pathlib import Path
import unittest
from opensampl_source import read_app_header, read_app_sources

CPP = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
SESSION = (Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_session.cpp').read_text()
HDR = read_app_header(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.h')

class ProjectManager134(unittest.TestCase):
    def test_controls_and_footer(self):
        self.assertIn('controls[3] = "B1 BACK"', CPP)
        self.assertIn('controls[4] = "B2 OPEN"', CPP)
        self.assertIn('controls[5] = "B3 SAVE"', CPP)
        self.assertIn('if (pg == 7 || pg == 4 ||', CPP)
    def test_save_resolves_overwrite_target(self):
        self.assertIn('projectOverwriteTarget = target;', CPP)
    def test_confirmations(self):
        for marker in ('projectLoadConfirm', 'projectNewConfirm', 'projectOverwriteConfirm', 'projectNewRequested'):
            self.assertIn(marker, CPP)
    def test_preview_default_and_scrolling(self):
        self.assertIn('projectPreviewEnabled {false}', HDR)
        self.assertIn('if (projectPreviewEnabled.load())', CPP)
        self.assertIn('NO PREVIEW WAV', CPP)
        self.assertIn('projectPreviewEnabled.store(enabled);\n        if (enabled) requestProjectPreview();', CPP)
        self.assertIn('if (page.load() == 4 && event.pad >= 0 && event.pad < 16) {\n'
                      '        if ((event.midi.status & 0xf0) == 0x90 && event.midi.value > 0)\n'
                      '            requestProjectPreview();', CPP)
    def test_new_resets_content(self):
        self.assertIn('bool OpenSamplApp::resetEmptyProject()', SESSION)
        self.assertIn('midiEditor.notes.clear();', SESSION)
        self.assertIn('playlist = opensampl_playlist::Playlist{};', SESSION)

if __name__ == '__main__': unittest.main()
