import pathlib
import unittest

CPP = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()

class SharedInsertEditorTests(unittest.TestCase):
    def test_single_shared_generic_parameter_bank(self):
        self.assertEqual(CPP.count('auto drawInsertParameterBank ='), 1)
        self.assertEqual(CPP.count('drawInsertParameterBank(count, selected, theme,'), 2)

    def test_shared_specialized_renderers(self):
        self.assertEqual(CPP.count('auto drawEq6Editor ='), 1)
        self.assertEqual(CPP.count('auto drawCompressorEditor ='), 1)
        self.assertEqual(CPP.count('drawEq6Editor('), 3)
        self.assertEqual(CPP.count('drawCompressorEditor('), 2)
        self.assertEqual(CPP.count('drawInsertEditorFrame(theme);'), 3)
