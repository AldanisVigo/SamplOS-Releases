import unittest
from pathlib import Path
from opensampl_source import read_app_sources

CPP = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class SequenceCopy248(unittest.TestCase):
    def test_replacing_active_destination_restores_cloned_kit(self):
        method = CPP.split('void OpenSamplApp::duplicateSequence(', 1)[1].split('void OpenSamplApp::surface(', 1)[0]
        self.assertIn('if (activePattern.load() == destination)', method)
        self.assertIn('restoreSoundKit(destination);', method)
        self.assertIn('stopGeneration.fetch_add(1, std::memory_order_release);', method)
        self.assertIn('chooseSequence(destination);', method)

if __name__ == '__main__':
    unittest.main()
