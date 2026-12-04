from pathlib import Path
import unittest

SOURCE = (Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp").read_text()


class ArrangerPlaybackContext(unittest.TestCase):
    def test_browser_keeps_the_arranger_clock(self):
        browser = SOURCE.split("void OpenSamplApp::openBrowser", 1)[1].split("namespace {", 1)[0]
        self.assertIn("usesArrangerPlayback(5)", browser)
        self.assertIn("usesArrangerPlayback(browserReturnPage)", browser)
        self.assertNotIn("midiAbsoluteTick.store", browser)
        self.assertNotIn("playing.store", browser)

    def test_default_source_uses_the_timeline_except_for_the_sequence_editor(self):
        route = SOURCE.split("bool OpenSamplApp::usesArrangerPlayback", 1)[1]
        route = route.split("void OpenSamplApp::publishPlaylist", 1)[0]
        self.assertIn("if (currentPage == 2) return false;", route)
        self.assertIn("browserReturnPage == 7", route)
        self.assertIn("!publishedPlaylist()->empty()", route)
        self.assertIn("playlistMode.store(usesArrangerPlayback(activePage)", SOURCE)
