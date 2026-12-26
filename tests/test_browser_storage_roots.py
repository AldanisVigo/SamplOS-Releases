"""Source integration guards for confirmed MPC Sample storage locations."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

APP = Path(__file__).resolve().parents[1] / 'src/opensampl'
SRC = read_app_sources(APP / 'opensampl_app.cpp')

class BrowserStorageRoots(unittest.TestCase):
    def test_verified_roots(self):
        for root in ('/content/Samples', '/data/UserContent/Samples/User', '/media/OpenSamplOS'):
            self.assertIn(root, SRC)
    def test_folder_navigation_and_containment(self):
        for token in ('browserEnter()', 'browserBack()', 'browserWithin(', 'isSymbolicLink()', 'findFilesAndDirectories'):
            self.assertIn(token, SRC)
    def test_assign_only_supported_browser_media(self):
        start = SRC.index("void OpenSamplApp::browserOpenOrLoad()")
        end = SRC.index("bool OpenSamplApp::browserBack()", start)
        handler = SRC[start:end]
        guard = handler.index("if (!opensampl_browser::withinSource(file, sourceRoot)) return;")
        self.assertIn("if (!browserAudio(file) && !keygroup) return;", handler)
        self.assertLess(guard, handler.index("browserAssignments.push_back"))
        self.assertIn("queueBrowserFile((*files)[index]);", handler)
        self.assertIn("queueBrowserFile(sample.file, sample.root);", (APP / "opensampl_sample_match.cpp").read_text())
        self.assertIn("queueBrowserFile(item.file, item.root);", (APP / "opensampl_browser_search.cpp").read_text())
        self.assertIn('pad > 16 || !browserSelectedAudio()', SRC)

    def test_back_from_sources_returns_to_the_browser_origin(self):
        self.assertIn("if (previousPage != 5) browserReturnPage = previousPage;", SRC)
        back = SRC.split("bool OpenSamplApp::browserBack()", 1)[1]
        self.assertIn("page.store(browserReturnPage);", back.split("namespace {", 1)[0])
        self.assertIn('browserDirectory == juce::File() ? "B1 EXIT" : "B1 BACK"', SRC)

if __name__ == '__main__': unittest.main()
