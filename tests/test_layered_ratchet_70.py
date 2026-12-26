import pathlib, unittest
from opensampl_source import read_app_header, read_app_sources
ROOT = pathlib.Path(__file__).resolve().parents[1]
S = read_app_sources(ROOT/'src/opensampl/opensampl_app.cpp')
H = read_app_header(ROOT/'src/opensampl/opensampl_app.h')
class LayeredRatchet(unittest.TestCase):
    def test_free_running_pad_clocks(self):
        self.assertIn('std::array<double, 16> ratchetPadFramesLeft', H)
        self.assertIn('std::array<bool, 16> ratchetPadArmed', H)
        self.assertIn('for (int key = 0; key < 16; ++key)', S[S.index('if (ratchetMode && !syncedRatchet) {'):])
    def test_base_and_overlaid_rolls(self):
        part = S[S.index('if (ratchetMode && !syncedRatchet) {'):S.index('// 16 Levels note repeat')]
        self.assertIn('std::min(128, selectedRepeat * ratchetDivisions[key])', part)
        self.assertIn('levelsPadHeld[pad].load', part)
        self.assertIn('ratchetPadArmed[pad] = false', part)
    def test_pad_specific_velocity_and_independent_audio_voices(self):
        part = S[S.index('if (ratchetMode && !syncedRatchet) {'):S.index('// 16 Levels note repeat')]
        self.assertIn('levelsPadVelocity[pad].load', part)
        self.assertIn('std::max(1,4096/count/2),false', part)
        self.assertIn('levelHitMask |= uint64_t(1) << index;', part)
    def test_combined_mode_uses_transport_ticks_and_swing(self):
        start = S.index('if (state.syncedRatchet) {')
        end = S.index('absolute, ratchetVelocity, ratchetKey);', start)
        part = S[start:end]
        self.assertIn('levelsPadHeld[key].load', part)
        self.assertIn('midi_grid::repeatHitAt(repeatTick, division, state.swing, 2)', part)
        self.assertIn('candidate.duration < hit.duration', part)
        self.assertIn('state.playPadRepeats(state.frame, hit, record, renderedTick', part)
    def test_stop_clears_holds(self):
        self.assertIn('for (auto& heldPad : levelsPadHeld) heldPad.store(false', S)
if __name__=='__main__': unittest.main()
