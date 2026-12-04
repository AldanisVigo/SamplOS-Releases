import pathlib
import unittest

CPP = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()

class SelectorNavigation303(unittest.TestCase):
    def test_modal_navigation_before_pad_selection(self):
        modal = CPP.index('        // Page navigation must exit the modal')
        select = CPP.index('chooseSequence(target);', modal)
        body = CPP[modal:select]
        self.assertIn('is_button(event.input, SurfaceButton::Sample)', body)
        self.assertIn('is_button(event.input, SurfaceButton::Seq)', body)
        self.assertIn('event.pad == 11', body)
        self.assertIn('shiftHeld.load()', body)
        self.assertIn('page.store(0)', body)
        self.assertIn('page.store(2)', body)
        self.assertIn('page.store(7)', body)
        self.assertIn('shiftedPadConsumed[11].store(true)', body)
        self.assertNotIn('chooseSequence(', body)
