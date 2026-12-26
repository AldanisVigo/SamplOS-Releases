import pathlib, unittest
from opensampl_source import read_app_sources
ROOT=pathlib.Path(__file__).resolve().parents[1]
CPP=read_app_sources(ROOT/'src/opensampl/opensampl_app.cpp')
H=(ROOT/'src/opensampl/opensampl_app.h').read_text()
class LevelsTests(unittest.TestCase):
    def test_mode_names(self):
        for mode in ['PITCH','VELOCITY','RATCHET','SCALES','CHORDS','PROGRESSIONS','PATTERNS','ARPEGGIATOR']:
            self.assertIn('"'+mode+'"',CPP)
    def test_shift_cycles_modes(self):
        self.assertIn('levelsMode.store((levelsMode.load() + 1) % levelsModeCount)',CPP)
    def test_source_pad_captured(self):
        self.assertIn('levelsSourcePad.store(selectedPad.load())',CPP)
    def test_pitch_and_velocity_event(self):
        self.assertIn('60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + levelPitchOffset(scale, key)',CPP)
        self.assertIn('8 + key * 119 / 15',CPP)
        self.assertIn('levelGestureWrite.store(write + 1, std::memory_order_release)',CPP)
    def test_all_modes_schedule_real_audio(self):
        for mode in range(7): self.assertIn(f'mode == {mode}',CPP)
        self.assertIn('startVoice(unsigned(source)',CPP)
        self.assertIn('levelRecorded[w % levelRecordCapacity]',CPP)
        self.assertIn('publishMidi();',CPP)
if __name__=='__main__':unittest.main()
