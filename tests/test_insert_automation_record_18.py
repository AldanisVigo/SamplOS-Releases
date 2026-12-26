from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")
SAVE = (Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_project_save.cpp").read_text()

class InsertAutomationRecording(unittest.TestCase):
    def test_fader_records_selected_insert_parameter(self):
        self.assertIn("captureInsertAutomation(channel, int(fx), index, position);", SOURCE)

    def test_no_count_in_does_not_block_first_automation_point(self):
        self.assertIn("const bool waitingForCountIn = countInEnabled.load", SOURCE)
        self.assertIn("waitingForCountIn ||", SOURCE)

    def test_insert_record_does_not_create_midi_clip(self):
        mixer_rec = SOURCE.split("// The Arranger Mixer records mixer and insert gestures only.", 1)[1]
        mixer_rec = mixer_rec.split("if (is_control(event.input, SurfaceControl::Wheel))", 1)[0]
        self.assertIn("mixerAutomationTake = starting;", mixer_rec)
        self.assertNotIn("prepareArrangerMidiTake()", mixer_rec)

    def test_automation_saved_and_played(self):
        self.assertIn('"INSERT_AUTOMATION_V1 "', SAVE)
        self.assertIn("applyInsertAutomation();", SOURCE)

if __name__ == "__main__": unittest.main()
