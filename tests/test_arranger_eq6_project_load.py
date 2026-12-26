from pathlib import Path
import unittest


SOURCE = (Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_project_load.cpp").read_text()


class ArrangerEq6ProjectLoadTests(unittest.TestCase):
    def test_input_and_arranger_project_rows_allow_eq6(self):
        parser = SOURCE.split("struct InputFxRow", 1)[1].split("loadedCompressorParams", 1)[0]
        self.assertIn("maxArrangerFxType = opensampl_fx::arrangerEffectCount - 1", SOURCE)
        self.assertEqual(parser.count("fx.type>maxArrangerFxType"), 2)

    def test_project_publishes_sequence_kits_after_loading_inserts(self):
        restore = SOURCE.split("sequenceKits = std::move(loadedKits);", 1)[1]
        self.assertLess(restore.index("sequenceInsertKits = std::move(loadedInsertKits)"),
                        restore.index("publishSequenceSoundKit(sequence)"))
