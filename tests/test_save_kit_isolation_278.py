from pathlib import Path
import unittest

SOURCE = Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp'

class SaveKitIsolation278(unittest.TestCase):
    def test_save_does_not_overwrite_existing_sequence_kit(self):
        src = SOURCE.read_text()
        save = src.split('bool OpenSamplApp::saveProject(bool recovery, bool collect) {',1)[1].split('bool OpenSamplApp::resetEmptyProject()',1)[0]
        self.assertIn('if (!sequenceKits[size_t(savingSequence)])', save)
        self.assertIn('captureSoundKit(savingSequence);', save)
        self.assertNotIn('captureSoundKit(activePattern.load());', save)

    def test_legacy_pad_section_serializes_authoritative_kit(self):
        src = SOURCE.read_text()
        save = src.split('bool OpenSamplApp::saveProject(bool recovery, bool collect) {',1)[1]
        legacy = save.split('for (int pad = 0; pad < 128; ++pad) {',1)[1].split('for (int pattern = 0;',1)[0]
        self.assertIn('(*sequenceKits[size_t(savingSequence)])[size_t(pad)]', legacy)
        self.assertIn('const auto sample = slot.sample;', legacy)

if __name__ == '__main__': unittest.main()
