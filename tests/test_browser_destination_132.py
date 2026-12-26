"""The sound browser captures each file and destination on encoder push."""
from pathlib import Path
import unittest
from opensampl_source import read_app_header, read_app_sources

ROOT = Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / "src/opensampl/opensampl_app.cpp")
HEADER = read_app_header(ROOT / "src/opensampl/opensampl_app.h")


class BrowserDestination(unittest.TestCase):
    def test_destination_initialized_at_entry(self):
        self.assertIn("if (!forAudioTrack) browserDestinationPad.store(selectedPad.load());", CPP)
        self.assertIn("browserDestinationPad {0}", HEADER)

    def test_load_actions_capture_file_and_destination(self):
        self.assertIn("page.load() == 5) browserOpenOrLoad();", CPP)
        self.assertIn("if (browserForAudioTrack.load()) browserOpenOrLoad();", CPP)
        self.assertIn("audioClipImportRequest = AudioClipImportRequest{file, playlistTrack.load(), tick};", CPP)
        self.assertIn("importArrangerAudio(request->file, request->track, request->tick)", CPP)
        self.assertIn("browserAssignments.push_back({pad, activePattern.load(), file, sourceRoot});", CPP)
        self.assertIn("assignFile(unsigned(assignment.pad), assignment.file, true)", CPP)

    def test_tap_selects_and_auditions_pad_while_shift_previews_highlight(self):
        start = CPP.index("if (page.load() == 5 && event.pad >= 0")
        end = CPP.index("if (page.load() == 9 && event.pad >= 0", start)
        browser_pads = CPP[start:end]
        self.assertIn("browserForAudioTrack.load() || shiftHeld.load()", browser_pads)
        self.assertIn("browserDestinationPad.store(destination)", browser_pads)
        self.assertIn("activeBank.load() * 16 + event.pad", browser_pads)
        self.assertIn("requestPadPreview(destination)", browser_pads)
        self.assertIn("requestFilePreview(file, std::exp2", browser_pads)
        self.assertNotIn("startVoice", browser_pads)


if __name__ == "__main__":
    unittest.main()
