"""Source contracts for drum-key/piano-roll mapping."""
import pathlib
import unittest
from opensampl_source import read_app_header, read_app_sources
ROOT=pathlib.Path(__file__).resolve().parents[1]
CPP=read_app_sources(ROOT/'src/opensampl/opensampl_app.cpp')
GRID=(ROOT/'src/opensampl/midi_grid.h').read_text()
HEADER=read_app_header(ROOT/'src/opensampl/opensampl_app.h')
class PianoRollPitchMapping(unittest.TestCase):
    def test_distinct_pad_keys(self):
        self.assertIn('48 + (pad % 16)',GRID)
        self.assertIn('gridPitchTop {63}',HEADER)
    def test_all_note_creation_paths(self):
        self.assertIn('usesInstrument ? instrumentPadPitch(pad) : midi_grid::drum_key_for_pad(int(pad))',CPP)
        self.assertIn('recordPadNote(pad, notePitch',CPP)
        self.assertIn('midiEditor.add(lane, midi_grid::drum_key_for_pad(lane)',CPP)
        self.assertIn('const int pitch = instrumentNote >= 0 ? instrumentNote :', CPP)
        self.assertIn('midi_grid::drum_key_for_pad(int(pad)) + padPitch - 60', CPP)
        self.assertIn('midiEditor.add(event.pad, event.pitch',CPP)
    def test_sequencer_uses_transposed_key_without_changing_pad_tuning(self):
        trigger = CPP.split('const auto triggerMidiNotes =', 1)[1].split('const auto stepAtTick =', 1)[0]
        self.assertIn('midi_grid::sampler_pitch_for_note(note.lane, note.pitch)', trigger)
        self.assertIn('triggerMidiNotes(pattern, sourceTick, -1, 0, renderedTick, songSegmentStart)', CPP)
        self.assertIn('triggerMidiNotes(pattern, int(patternTick), clip.track, clip.id, renderedTick)', CPP)
        self.assertIn('60 + notePitch - drum_key_for_pad(pad)',GRID)
if __name__=='__main__': unittest.main()
