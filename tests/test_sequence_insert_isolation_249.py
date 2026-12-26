import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class SequenceInsertIsolation249(unittest.TestCase):
    def test_missing_insert_snapshot_clears_previous_fx(self):
        block = SOURCE.split('void OpenSamplApp::restoreSoundKit(int sequence)', 1)[1].split('void OpenSamplApp::assignManualChopsToNewSequence', 1)[0]
        self.assertIn('const InsertKit emptyInserts {}', block)
        self.assertIn(': emptyInserts', block)
        self.assertIn('insertEnabled[pad][fx].store(src.enabled)', block)

    def test_copy_without_source_insert_kit_clears_destination(self):
        block = SOURCE.split('void OpenSamplApp::duplicateSequence(int source, int destination)', 1)[1].split('void OpenSamplApp::surface(', 1)[0]
        self.assertIn('else sequenceInsertKits[size_t(destination)]=std::make_unique<InsertKit>();', block)
        self.assertNotIn('else sequenceInsertKits[size_t(destination)].reset()', block)

    def test_sequence_switch_initializes_missing_fx_snapshot(self):
        block = SOURCE.split('void OpenSamplApp::chooseSequence(int index, bool stopVoices)', 1)[1].split('void OpenSamplApp::duplicateSequence(', 1)[0]
        self.assertIn('if (!sequenceInsertKits[size_t(index)])', block)

if __name__ == '__main__': unittest.main()
