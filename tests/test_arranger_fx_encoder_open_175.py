import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class ArrangerFxEncoderOpen(unittest.TestCase):
    def test_encoder_handled_in_early_arranger_modal(self):
        modal = SOURCE.index('// Arranger mixer navigation must run before global page/mixer dispatch.')
        push = SOURCE.index('if (is_button(event.input, SurfaceButton::WheelPush))', modal)
        back = SOURCE.index('if (is_button(event.input, SurfaceButton::TopLeft))', modal)
        self.assertLess(push, back)
        section = SOURCE[push:back]
        self.assertIn('arrangerFxDetailOpen.store(!arrangerFxDetailOpen.load())', section)
        self.assertIn('arrangerFxParameter.store(0)', section)
        self.assertIn('if (type != 0)', section)
        self.assertIn('if (event.input.pressed)', section)

if __name__ == '__main__': unittest.main()
