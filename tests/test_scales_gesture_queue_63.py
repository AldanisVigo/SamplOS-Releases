"""Multiple pad strikes must survive between audio callbacks."""
import pathlib, unittest
from opensampl_source import read_app_header, read_app_sources
ROOT=pathlib.Path(__file__).resolve().parents[1]
CPP=read_app_sources(ROOT/'src/opensampl/opensampl_app.cpp')
H=read_app_header(ROOT/'src/opensampl/opensampl_app.h')
class GestureQueueTests(unittest.TestCase):
    def test_bounded_spsc_queue(self):
        self.assertIn('levelGestureCapacity = 256',H)
        self.assertIn('levelGestures[write % levelGestureCapacity] = {mode, event.pad, int(event.midi.value),\n                    progressionStrum.load(std::memory_order_relaxed), press}',CPP)
        self.assertIn('levelGestureWrite.store(write + 1, std::memory_order_release)',CPP)
        self.assertIn('levelGestureWrite.load(std::memory_order_acquire)',CPP)
        self.assertIn('while (gestureRead != gestureEnd)',CPP)
        self.assertIn('levelGestureOverflow.fetch_add(1',CPP)
    def test_no_single_slot_serial(self):
        self.assertNotIn('levelGesture.serial',CPP)
