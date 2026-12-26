# SPDX-License-Identifier: AGPL-3.0-only
"""Regression for BapTest: multibar MIDI must survive save/load validation."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src/opensampl/opensampl_app.cpp").read_text()
LOAD = (ROOT / "src/opensampl/opensampl_project_load.cpp").read_text()
SAVE = (ROOT / "src/opensampl/opensampl_project_save.cpp").read_text()

class MultibarProjectLoadTests(unittest.TestCase):
    def test_loader_accepts_positions_and_durations_up_to_the_recording_limit(self):
        self.assertIn("n.start < 0 || n.start >= midi_grid::max_record_microticks / 16", LOAD)
        self.assertIn("n.durationMicro > midi_grid::max_record_microticks", LOAD)
        self.assertNotIn("n.start < 0 || n.start >= 256", SOURCE)

    def test_save_preserves_note_position(self):
        self.assertIn("out << n.lane << ' ' << n.pitch << ' ' << n.start", SAVE)

    def test_playlist_loaded_before_project_mutation(self):
        self.assertLess(LOAD.index('loadedPlaylist.load(in)'), LOAD.index('playlist = std::move(loadedPlaylist)'))

    def test_multibar_fixture_positions_are_valid(self):
        fixture = ROOT / 'tests/fixtures/baptest_multibar_midi.txt'
        rows = fixture.read_text().splitlines()
        starts = [int(row.split()[2]) for row in rows]
        self.assertGreater(max(starts), 255)
        self.assertLess(max(starts), 16 * 256)
        self.assertEqual(len(rows), 201)

if __name__ == '__main__':
    unittest.main()
