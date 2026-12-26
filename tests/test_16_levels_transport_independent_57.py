import pathlib, unittest
from opensampl_source import read_app_sources
S=read_app_sources(pathlib.Path(__file__).resolve().parents[1]/"src/opensampl/opensampl_app.cpp")
class LevelsTransportIndependent(unittest.TestCase):
    def test_scheduler_precedes_transport_gate(self):
        frame = S.index('for (unsigned frame = 0; frame < audio_frames; ++frame)')
        scheduler = S.index('renderLevelFrame(levelFrame)', frame)
        transport = S.index('renderSequencerFrame(sequencerFrame)', frame)
        self.assertLess(scheduler, transport)
        levels = S.split('bool OpenSamplApp::renderLevelFrame(', 1)[1]
        self.assertIn('startVoice(unsigned(source)', levels)

    def test_count_in_cannot_skip_performance(self):
        frame = S.index('for (unsigned frame = 0; frame < audio_frames; ++frame)')
        self.assertLess(S.index('renderLevelFrame(levelFrame)', frame),
                        S.index('renderSequencerFrame(sequencerFrame)', frame))
        transport = S.split('bool OpenSamplApp::renderSequencerFrame(', 1)[1]
        self.assertIn('if (countInBeats != 0)', transport)
if __name__=="__main__": unittest.main()
