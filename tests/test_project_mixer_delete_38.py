import unittest
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
CPP = (ROOT/'src/opensampl/opensampl_app.cpp').read_text()
HDR = (ROOT/'src/opensampl/opensampl_app.h').read_text()
class ProjectMixerDeleteTests(unittest.TestCase):
    def test_insert_state_roundtrip(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', CPP)
        self.assertIn('INSERTS_V18', CPP)
        for name in ('insertEnabled', 'insertType', 'insertAmount', 'insertMix', 'insertPresetIndex'):
            self.assertIn(f'{name}[pad][fx].load()', CPP if name not in ('insertExtra', 'eq6Params') else CPP.replace('[pad][fx][i]', '[pad][fx]'))
            self.assertIn(f'{name}[pad][fx].store(', CPP if name not in ('insertExtra', 'eq6Params') else CPP.replace('[pad][fx][i]', '[pad][fx]'))
        self.assertIn('for (const auto& v : insertExtra[pad][fx])', CPP)
        self.assertIn('for (const auto& v : eq6Params[pad][fx])', CPP)
        self.assertIn('insertExtra[pad][fx][i].store(', CPP)
        self.assertIn('eq6Params[pad][fx][i].store(', CPP)
    def test_delete_confirmation(self):
        self.assertIn('projectDeleteConfirm', HDR)
        self.assertIn('THIS CANNOT BE UNDONE', CPP)
        self.assertIn('projectDeleteRequested.store(true)', CPP)
        self.assertIn('projectDeleteConfirm.exchange(false)', CPP)
        self.assertIn('ERASE: DELETE', CPP)
        self.assertIn('target.deleteFile()', CPP)
    def test_legacy_versions(self):
        self.assertIn('version < 7 || version > 67', CPP)
if __name__=='__main__': unittest.main()
