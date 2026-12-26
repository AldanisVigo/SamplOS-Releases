"""Source-level regression checks; not a substitute for compiling the C++ app."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

ROOT = Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / 'src/opensampl/opensampl_app.cpp')
LOAD = (ROOT / 'src/opensampl/opensampl_project_load.cpp').read_text()
SAVE = (ROOT / 'src/opensampl/opensampl_project_save.cpp').read_text()
HEADER = (ROOT / 'src/opensampl/opensampl_app.h').read_text()
CUT_TOOLS = (ROOT / 'src/opensampl/opensampl_offline_sample_edit.cpp').read_text()

class OpenSamplSourceIntegration(unittest.TestCase):
    def test_pitch_applies_to_playback_and_is_bounded(self):
        self.assertIn('double(sound ? sound->pitch : slots[pad].pitch.load', CPP)
        self.assertIn('sl.pitch.store(std::clamp(sl.pitch.load() + delta, -24, 24))', CPP)
        publisher = CPP.split('void OpenSamplApp::publishSampleEditFields', 1)[1].split('OpenSamplApp::sampleEq6Parameters', 1)[0]
        self.assertIn('copy(saved.pitch, live.pitch)', publisher)
        self.assertIn('copy(saved.fineTune, live.fineTune)', publisher)
        self.assertIn('publishSequenceSoundKit(sequence)', publisher)
        self.assertIn('publishSampleEditFields(unsigned(pad), tab, c);', CPP)
        self.assertNotIn('applySamplePitchEdit(pad, targetTab)', CPP)
        self.assertIn('startSampleStretch(pad, 1.0, pitch)', CUT_TOOLS)
        self.assertIn('std::atomic<int> pitch {0}', HEADER)

    def test_pitch_round_trip_in_current_project(self):
        self.assertIn('out << \"OPENSAMPL 39\\n\"', SAVE)
        self.assertIn('slot.pitch.load()', CPP)
        self.assertIn('slot.pitch.store(row.pitch)', LOAD)
        self.assertIn('version < 7 || version > 73', LOAD)
        self.assertIn('>> row.pitch >> row.reverse >> row.loop', LOAD)

    def test_browser_rescan_and_recording_visibility(self):
        self.assertIn('if (action == "os-rescan")', CPP)
        self.assertIn('if (out.good()) {', CPP)
        self.assertIn('scanBrowser(); notice.store(1);', CPP)
        self.assertIn('playlist.add(std::move(clip))', CPP)
        self.assertIn('browserDirectory.findChildFiles', CPP)
        self.assertIn('juce::File root("/media/OpenSamplOS")', CPP)
        self.assertIn('juce::File fatRoot("/media/OPENSAMPLOS")', CPP)
        self.assertIn('sdRoot().getChildFile("SamplOS/Recordings")', CPP)

if __name__ == '__main__': unittest.main()

class OpenSamplV5SourceIntegration(unittest.TestCase):
    def test_reverse_loop_saved_and_loaded(self):
        self.assertIn('slot.reverse.load()', CPP)
        self.assertIn('slot.loop.load()', CPP)
        self.assertIn('slot.reverse.store(row.reverse != 0)', LOAD)
        self.assertIn('slot.loop.store(row.loop != 0)', LOAD)
        self.assertIn('>> row.pitch >> row.reverse >> row.loop', LOAD)

    def test_reverse_loop_audio_and_commands(self):
        self.assertIn('voice.position += voice.reverse ? -speed : speed', CPP)
        self.assertIn('c.loop = slot.loop.load(std::memory_order_relaxed)', CPP)
        self.assertIn('control.loop', CPP)
        self.assertIn('if (action == "os-reverse" || action == "os-loop")', CPP)
        self.assertIn('os-reverse os-loop', HEADER)
