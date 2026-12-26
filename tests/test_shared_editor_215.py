import pathlib
import unittest
from opensampl_source import read_app_sources

CPP = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class SharedInsertEditorTests(unittest.TestCase):
    def test_single_shared_generic_parameter_bank(self):
        self.assertEqual(CPP.count('void drawInsertParameterBank('), 1)
        self.assertEqual(CPP.count('drawInsertParameterBank(count, selected, theme,'), 3)

    def test_shared_specialized_renderers(self):
        self.assertEqual(CPP.count('void OpenSamplApp::drawEq6Editor('), 1)
        self.assertEqual(CPP.count('void PagePainter::drawCompressorEditor('), 1)
        self.assertEqual(CPP.count('drawEq6Editor(paint,'), 3)
        self.assertEqual(CPP.count('paint.drawCompressorEditor('), 2)
        self.assertEqual(CPP.count('paint.drawInsertEditorFrame(theme);'), 4)
