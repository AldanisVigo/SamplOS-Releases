import unittest
from pathlib import Path
from opensampl_source import read_app_header, read_app_sources
ROOT = Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT/'src/opensampl/opensampl_app.cpp')
LOAD = (ROOT/'src/opensampl/opensampl_project_load.cpp').read_text()
SAVE = (ROOT/'src/opensampl/opensampl_project_save.cpp').read_text()
HDR = read_app_header(ROOT/'src/opensampl/opensampl_app.h')
class ProjectMixerDeleteTests(unittest.TestCase):
    def test_insert_state_roundtrip(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', SAVE)
        self.assertIn('INSERTS_V18', SAVE)
        for name in ('insertEnabled', 'insertType', 'insertAmount', 'insertMix', 'insertPresetIndex'):
            self.assertIn(f'{name}[pad][fx].load()', SAVE)
            self.assertIn(f'{name}[pad][fx].store(', LOAD)
        self.assertIn('for (const auto& v : insertExtra[pad][fx])', SAVE)
        self.assertIn('for (const auto& v : eq6Params[pad][fx])', SAVE)
        self.assertIn('insertExtra[pad][fx][i].store(', LOAD)
        self.assertIn('eq6Params[pad][fx][i].store(', LOAD)
    def test_delete_confirmation(self):
        self.assertIn('projectDeleteConfirm', HDR)
        self.assertIn('THIS CANNOT BE UNDONE', CPP)
        self.assertIn('projectDeleteRequested.store(true)', CPP)
        self.assertIn('projectDeleteConfirm.exchange(false)', CPP)
        self.assertIn('ERASE: DELETE', CPP)
        self.assertIn('target.deleteFile()', CPP)
    def test_legacy_versions(self):
        self.assertIn('version < 7 || version > 73', LOAD)
if __name__=='__main__': unittest.main()
