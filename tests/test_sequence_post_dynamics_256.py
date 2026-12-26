import pathlib
import unittest
from opensampl_source import read_app_header, read_app_sources
ROOT = pathlib.Path(__file__).resolve().parents[1]
CPP = read_app_sources(ROOT / "src/opensampl/opensampl_app.cpp")
HEADER = read_app_header(ROOT / "src/opensampl/opensampl_app.h")
class SequencePostDynamics(unittest.TestCase):
    def test_voice_owns_dynamics_state(self):
        for token in ("postLimiterEnvelope", "postPanPhase", "postGateState", "postDeEsserState"):
            self.assertIn(token, HEADER)
            self.assertIn("voice." + token, CPP)
    def test_sequence_snapshot(self):
        self.assertIn("if (voice.active && voice.insertKit)", CPP)
        self.assertIn("const auto* saved = voice.insertKit ? &(*voice.insertKit)[pad][fx] : nullptr;", CPP)
    def test_live_post_chain_retained(self):
        self.assertIn("insertGateState[pad][slotIndex]", CPP)
        self.assertIn("insertDeEsserState[pad][slotIndex]", CPP)
