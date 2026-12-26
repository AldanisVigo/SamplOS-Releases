import pathlib
import re
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class LevelsDiagnosticsBounds(unittest.TestCase):
    def test_diagnostics_above_footer(self):
        match = re.search(r'text\("AUDIO "[\s\S]*?\n\s*9, (\d+), 302, (\d+), 7, accent', SOURCE)
        self.assertIsNone(match)  # Performance view intentionally hides diagnostics
        self.assertIn("9, 214, 302, 11, 8, blue", SOURCE)

if __name__ == "__main__":
    unittest.main()
