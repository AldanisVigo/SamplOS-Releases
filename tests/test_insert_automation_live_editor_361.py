"""Regression guard: automation playback isn't disabled by a closed insert editor."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources
SOURCE=read_app_sources(Path(__file__).resolve().parents[1]/'src/opensampl/opensampl_app.cpp')
class InsertAutomationLiveEditor(unittest.TestCase):
    def test_live_slider_protection_only_with_editor_visible(self):
        start=SOURCE.index('// Protect the live slider only while its editor is actually open.')
        end=SOURCE.index('continue;',start)
        block=SOURCE[start:end]
        for condition in ('arrangerMixerOpen.load()', 'arrangerInputInsertsOpen.load()', 'arrangerFxDetailOpen.load()'):
            self.assertIn(condition,block)
    def test_capture_is_called_from_fader(self):
        self.assertIn('captureInsertAutomation(channel, int(fx), index, position);',SOURCE)
if __name__=='__main__': unittest.main()
