import unittest
from pathlib import Path
from opensampl_source import read_app_sources
CPP = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class SequenceCopy247(unittest.TestCase):
    def test_copy_clears_stale_destination_kit_when_source_is_empty(self):
        self.assertIn('else\n        sequenceKits[size_t(destination)]=std::make_unique<SoundKit>();', CPP)
    def test_confirmation_required_for_occupied_sequence(self):
        self.assertIn('if (sequenceCreated[size_t(target)].load()) sequenceCopyConfirm.store(target)', CPP)
        self.assertIn('duplicateSequence(sequenceCopySource.load(), sequenceCopyConfirm.load())', CPP)
    def test_chop_destination_is_fresh(self):
        self.assertIn('sequenceKits[size_t(next)]=std::make_unique<SoundKit>();', CPP)
        self.assertIn('sequenceInsertKits[size_t(next)]=std::make_unique<InsertKit>();', CPP)
