from pathlib import Path
import unittest
from opensampl_source import read_app_header, read_app_sources
root=Path(__file__).resolve().parents[1]
s=read_app_sources(root/'src/opensampl/opensampl_app.cpp')
h=read_app_header(root/'src/opensampl/opensampl_app.h')
keypad=(root/'src/opensampl/opensampl_lyrics.cpp').read_text()
editor=(root/'src/opensampl/lyrics_editor.h').read_text()
presets=(root/'src/opensampl/project_name_presets.h').read_text()
class ProjectNaming136(unittest.TestCase):
 def test_preset_categories(self):
  for label in ('projectDrums','projectBass','projectKeys','projectSynths','projectGuitars','projectOrchestral','projectVocals','projectSamples','projectEffects','projectSections','projectProduction','projectMixing','projectGenres','projectGeneral'):
   self.assertIn(label,presets)
 def test_shortcuts(self):
  for marker in ('projectNameClearConfirm','projectNamePresetsOpen','SurfaceButton::Erase','SurfaceButton::Minus','SurfaceButton::Plus','projectPresetChooseCategory'):
   self.assertIn(marker,s)
 def test_project_names_use_the_shared_pad_keyboard(self):
  self.assertIn("projectNameEditor.tapPad(event.pad, Clock::now(), false)", keypad)
  self.assertIn("case 14: toggleCase();", editor)
 def test_presets_insert_editable_text(self):
  self.assertIn('projectNameEditor.reset(cat.names[size_t(projectPresetIndex.load())])',s)
 def test_header_state(self):
  self.assertIn('projectNameClearConfirm {false}',h)
  self.assertIn('projectNamePresetsOpen {false}',h)
if __name__=='__main__': unittest.main()
