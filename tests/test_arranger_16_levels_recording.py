from pathlib import Path
import unittest
from opensampl_source import read_app_sources


SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")


class ArrangerLevelsRecordingTests(unittest.TestCase):
    def test_recording_creates_an_independent_sequence_with_the_live_pad_kit(self):
        take = SOURCE.split("void OpenSamplApp::prepareArrangerMidiTake()", 1)[1]
        take = take.split("void OpenSamplApp::publishPlaylist()", 1)[0]
        allocator = SOURCE.split("int OpenSamplApp::freeArrangerSequence(", 1)[1]
        allocator = allocator.split("int OpenSamplApp::instrumentChangeSequence", 1)[0]
        self.assertIn("!sequenceCreated[size_t(index)].load() && !referenced[size_t(index)]", allocator)
        self.assertIn("pattern = freeArrangerSequence()", take)
        self.assertIn("clip.source = std::to_string(pattern + 1)", take)
        self.assertIn("std::make_unique<SoundKit>(*sequenceKits[src])", take)
        self.assertIn("manualArrangerRecordSequence != active", take)
        self.assertIn("chooseSequence(pattern, !running)", take)
        self.assertLess(take.index("publishSequenceSoundKit(pattern)"), take.index("publishPlaylist();"))
        self.assertIn("if (clip.track != track) continue;", take)

    def test_queued_notes_follow_the_recording_clip_after_leaving_levels(self):
        drain = SOURCE.split("// Drain performance recording", 1)[1]
        drain = drain.split("const int undoRequest", 1)[0]
        self.assertIn("playlist.find(e.clipId)", drain)
        self.assertNotIn("levelsFromArranger.load", drain)
        self.assertNotIn("playlistSelected.load", drain)
        self.assertIn("midi_grid::drum_key_for_pad(e.pad) + e.pitch - 60", drain)

    def test_arranger_recording_preserves_the_transport_loop(self):
        advance = SOURCE.split("const int64_t vocalEnd =", 1)[1].split("midiPhase -=", 1)[0]
        self.assertIn("nextAbsoluteTick >= arrangerLoopEndTick() ? arrangerLoopStartTick()", advance)
        self.assertIn("requestCaptureStop();", advance)
        self.assertNotIn("levelsRecordClipId", advance)
        take = SOURCE.split("void OpenSamplApp::prepareArrangerMidiTake()", 1)[1]
        self.assertIn("arrangerRecordStartTick(page.load() == 7 ? cursor : requestedTick)", take)
        self.assertIn("clip.length = std::min(clip.sourceLength, nextStart - at)", take)
