import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp"

class ProjectDialogVisibleTests(unittest.TestCase):
    def test_overlay_precedes_projects_page_early_return(self):
        source = read_app_sources(SOURCE)
        draw = source.split("void OpenSamplApp::draw(juce::Graphics& g) {", 1)[1].split("void OpenSamplApp::publishTypedArrangement()", 1)[0]
        assert draw.index("projectOperationVisible.load(std::memory_order_acquire)") < draw.index("if (pg == 7 || pg == 4 || pg == 3) return;")
        assert draw.index("projectLoading.load(std::memory_order_acquire)") < draw.index("if (pg == 7 || pg == 4 || pg == 3) return;")
        self.assertIn("PROJECT LOADING FAILED", draw)
        self.assertIn("B1: DISMISS", draw)

if __name__ == "__main__": unittest.main()
