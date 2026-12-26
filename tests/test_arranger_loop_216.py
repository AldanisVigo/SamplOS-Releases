from pathlib import Path
import unittest
from opensampl_source import read_app_header, read_app_sources
ROOT=Path(__file__).resolve().parents[1]
CPP=read_app_sources(ROOT/'src/opensampl/opensampl_app.cpp')
LOAD=(ROOT/'src/opensampl/opensampl_project_load.cpp').read_text()
SAVE=(ROOT/'src/opensampl/opensampl_project_save.cpp').read_text()
HDR=read_app_header(ROOT/'src/opensampl/opensampl_app.h')
class ArrangerLoopTests(unittest.TestCase):
    def test_loop_state(self):
        for token in ('arrangerLoopEnabled','arrangerLoopBars','arrangerLoopStartBar','arrangerLoopEditing'):
            self.assertIn(token,HDR)
    def test_bar_boundary(self):
        self.assertIn('int64_t(std::clamp(arrangerLoopBars.load(std::memory_order_relaxed), 1, 256)) * projectBarTicks()',CPP)
        self.assertIn('nextAbsoluteTick >= arrangerLoopEndTick() ? arrangerLoopStartTick() : nextAbsoluteTick',CPP)
    def test_controls(self):
        self.assertIn('arrangerLoopEditing.store(!arrangerLoopEditing.load())',CPP)
        self.assertIn('arrangerLoopEnabled.store(!arrangerLoopEnabled.load())',CPP)
    def test_persistence(self):
        self.assertIn('"ARRANGER_LOOP "',SAVE)
        self.assertIn('marker == "ARRANGER_LOOP"',LOAD)
