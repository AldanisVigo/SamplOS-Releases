import pathlib, unittest
from opensampl_source import read_app_header, read_app_sources
ROOT=pathlib.Path(__file__).resolve().parents[1]
CPP=read_app_sources(ROOT/'src/opensampl/opensampl_app.cpp')
HDR=read_app_header(ROOT/'src/opensampl/opensampl_app.h')
class ScalesOctave(unittest.TestCase):
    def test_octave_atomic(self): self.assertIn('std::atomic<int> levelsOctave {0}', HDR)
    def test_knob(self): self.assertIn('SurfaceControl::K3', CPP); self.assertIn('levelsOctave.store(', CPP)
    def test_audio_pitch(self): self.assertIn('12 * levelsOctave.load(std::memory_order_relaxed)', CPP)
    def test_pad_labels(self): self.assertIn('12 * levelsOctave.load() + levelScaleSemitone', ' '.join(CPP.split()))
    def test_legend(self): self.assertIn('"K3 OCTAVE"', CPP)
if __name__=='__main__': unittest.main()
