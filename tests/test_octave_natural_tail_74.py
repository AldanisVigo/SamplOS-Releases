import pathlib, unittest
from opensampl_source import read_app_sources
S=read_app_sources(pathlib.Path(__file__).resolve().parents[1]/"src/opensampl/opensampl_app.cpp")
class OctaveAndTail(unittest.TestCase):
 def test_octave_modes(self):
  self.assertIn('levelsMode.load() == 0 || levelsMode.load() == 3 || levelsMode.load() == 4 || levelsMode.load() == 5', ' '.join(S.split()))
  self.assertIn('levelsMode.load() == levelsArpMode) && !event.syncing && is_control(event.input, SurfaceControl::K3)', S)
 def test_pitch_octave(self): self.assertIn('60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + levelPitchOffset(scale, key)',S)
 def test_chords_octave(self): self.assertIn('60+root+12 * levelsOctave.load(std::memory_order_relaxed)+chords[key][n]',S)
 def test_sample_natural_tail(self):
  self.assertIn('hit.duration < 0 ? -1.0',S)
  self.assertIn('durationSeconds = -1.0;',S)
  self.assertIn('velocity,-1);',S)
