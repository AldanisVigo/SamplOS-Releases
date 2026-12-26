import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp"
HEADER = SOURCE.with_suffix(".h")

class ArrangerPatternFades284(unittest.TestCase):
    def test_pattern_voice_retains_origin_clip(self):
        code = read_app_sources(SOURCE)
        self.assertIn("triggerMidiNotes(pattern, int(patternTick), clip.track, clip.id, renderedTick)", code)
        self.assertIn("note.durationMicro, track, pattern, clipId, false, note.pitch, -1, note.pan, note.chop,", code)
        self.assertIn("voice.arrangerClipId = arrangerClipId;", code)
        self.assertIn("uint64_t arrangerClipId = 0", HEADER.read_text())

    def test_pattern_audio_applies_envelope_before_track_bus(self):
        code = read_app_sources(SOURCE)
        self.assertIn("const auto id = voices[voiceIndex].arrangerClipId", code)
        self.assertIn("opensampl_playlist::envelope(*patternClip, localTick)", code)
        self.assertIn("const float envelope = voice.hasTimeFx ? 1.f : clipEnvelope;", code)
        self.assertIn("voice.lastLeft = channelL * (gain * envelope)", code)
        self.assertIn("bus.l += channelL * envelope;", code)

    def test_audio_clip_envelope_preserved(self):
        self.assertIn("opensampl_playlist::envelope(clip,int64_t(local))", read_app_sources(SOURCE))
