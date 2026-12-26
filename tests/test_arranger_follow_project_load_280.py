import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
LOAD = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_project_load.cpp').read_text()

class ArrangerFollowProjectLoad280(unittest.TestCase):
    def test_project_load_opens_arranger(self):
        block = SOURCE[SOURCE.index('if (loadRequested.exchange(false))'):SOURCE.index('if (projectNewRequested.exchange(false))')]
        self.assertIn('page.store(7);', block)
        self.assertNotIn('page.store(0);', block)
    def test_k2_follow_works_with_clip_selected(self):
        block = SOURCE[SOURCE.index('// Clockwise enables follow.'):SOURCE.index('// Playlist clip controls:', SOURCE.index('// Clockwise enables follow.'))]
        self.assertIn('SurfaceControl::K2', block)
        self.assertNotIn('playlist.find', block)
        self.assertIn('value != arrangerFollowK2Last', block)
        self.assertIn('const bool enabled = value > arrangerFollowK2Last', block)
        self.assertIn('enabled == arrangerFollowPlayhead.load()', block)
        self.assertIn('arrangerFollowPlayhead.store(enabled)', block)
    def test_k2_is_not_fade_control(self):
        block = SOURCE[SOURCE.index('// Playlist clip controls:'):SOURCE.index('// Mixer fader:', SOURCE.index('// Playlist clip controls:'))]
        self.assertNotIn('SurfaceControl::K2', block)
        self.assertIn('c.fadeOut', block)
    def test_loop_controls_unchanged(self):
        self.assertIn('arrangerLoopEnabled.store(loadedLoopEnabled)', LOAD)
        self.assertIn('arrangerLoopBars.store(loadedLoopBars)', LOAD)

if __name__ == '__main__': unittest.main()
