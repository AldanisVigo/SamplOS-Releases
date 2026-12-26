import pathlib, unittest
from opensampl_source import read_app_header, read_app_sources
S=read_app_sources(pathlib.Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_app.cpp')
H=read_app_header(pathlib.Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_app.h')
class MomentaryRatchet(unittest.TestCase):
    def test_press_and_release_publish_held_state(self):
        self.assertIn('levelsHeldRatchet.store(mode == 2 ? event.pad : -1', S)
        self.assertIn('levelsHeldRatchet.store(-1, std::memory_order_release)', S)
    def test_ratchet_not_prescheduled_on_press(self):
        start=S.index('else if (mode == 2) {')
        end=S.index('} else if (mode == 3)',start)
        self.assertNotIn('schedule(',S[start:end])
    def test_free_running_ratchet_checks_held_pads(self):
        start=S.index('if (ratchetMode && !syncedRatchet) {')
        self.assertLess(S.index('renderLevelFrame(levelFrame)'), S.index('renderSequencerFrame(sequencerFrame)'))
        self.assertIn('levelsPadHeld[pad].load(std::memory_order_acquire)',S[start:S.index('// 16 Levels note repeat',start)])
        self.assertIn('ratchetPadFramesLeft',H)
if __name__=='__main__': unittest.main()
