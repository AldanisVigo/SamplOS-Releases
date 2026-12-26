import pathlib, unittest
from opensampl_source import read_app_sources
S=read_app_sources(pathlib.Path(__file__).resolve().parents[1]/"src/opensampl/opensampl_app.cpp")
class LevelsTransportIndependent(unittest.TestCase):
    def test_scheduler_precedes_transport_gate(self):
        frame=S.index('for (unsigned frame = 0; frame < audio_frames; ++frame)')
        running=S.index('if (running) {',frame)
        scheduler=S.index('// Performance hits are scheduled in audio frames',frame)
        voice=S.index('startVoice(unsigned(source)',scheduler)
        self.assertLess(scheduler,running)
        self.assertLess(voice,running)
    def test_count_in_cannot_skip_performance(self):
        frame=S.index('for (unsigned frame = 0; frame < audio_frames; ++frame)')
        voice=S.index('startVoice(unsigned(source)',frame)
        count_in=S.index('if (countInBeats != 0)',frame)
        self.assertLess(voice,count_in)
if __name__=="__main__": unittest.main()
