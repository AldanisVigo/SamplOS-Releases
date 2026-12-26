from pathlib import Path
import unittest

LOAD = (Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_project_load.cpp").read_text()
SAVE = (Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_project_save.cpp").read_text()


class FlexerProjectSettings(unittest.TestCase):
    def test_project_saves_the_actual_scratch_file_and_controls(self):
        save = SAVE.split('out << "FLEXER_SETTINGS_V1 "', 1)[1].split("out.close()", 1)[0]
        self.assertIn("flexerQuantize.load()", save)
        self.assertIn("flexerScratchSourcePad", save)
        self.assertIn("flexerWet.load()", save)
        self.assertIn("scratch->path.toStdString()", save)

    def test_project_restores_the_scratch_file_before_enabling_sample_mode(self):
        restore = LOAD.split("flexerQuantize.store(loadedFlexerQuantize", 1)[1]
        self.assertIn("flexerWet.store(loadedFlexerAmount", restore)
        self.assertIn("flexerScratchSourcePad = loadedFlexerSourcePad;", restore)
        self.assertLess(restore.index("std::atomic_store(&flexerScratchSample, restoredScratchSample)"),
                        restore.index("flexerSampleMode.store(restoredScratchSample != nullptr"))
