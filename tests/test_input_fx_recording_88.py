import pathlib
import unittest
from opensampl_source import read_app_sources

CPP = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")
SAVE = (pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_project_save.cpp").read_text()
LOAD = (pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_project_load.cpp").read_text()

class InputFxRecordingContract(unittest.TestCase):
    def test_recording_switches_between_processed_and_adc(self):
        self.assertIn('opensampl_input_capture::process(', CPP)
        self.assertIn('arrangerRecordWet.load(std::memory_order_relaxed)', CPP)
        self.assertIn('streamBlock[streamFrames * 2] = captureFrame.recordL;', CPP)
        self.assertIn('streamBlock[streamFrames * 2 + 1] = captureFrame.recordR;', CPP)
        capture = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/arranger_input_capture.h').read_text()
        self.assertIn('wetRecording?pcm(l):static_cast<int16_t>(adcL>>16)', capture)
        self.assertIn('wetRecording?pcm(r):static_cast<int16_t>(adcR>>16)', capture)
    def test_record_mode_persists_and_validates(self):
        self.assertIn('INPUT_RECORD_V23', SAVE)
        self.assertIn('(loadedRecordWet!=0 && loadedRecordWet!=1)', LOAD)
        self.assertIn('arrangerRecordWet.store(loadedRecordWet!=0)', LOAD)
    def test_ui_toggle_exists(self):
        self.assertIn('if (shiftHeld.load()) arrangerRecordWet.store(!arrangerRecordWet.load())', CPP)

if __name__ == '__main__': unittest.main()
