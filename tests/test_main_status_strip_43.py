import pathlib
import unittest

SOURCE = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()

class MainStatusStrip(unittest.TestCase):
    def test_edge_to_edge_progress(self):
        self.assertIn('g.fillRect(0, 29, 320, 3);', SOURCE)
    def test_main_notice_in_footer(self):
        self.assertIn('if (pg == 0 && notice.load() != 0 && notice.load() < normalizedSampleNotice)', SOURCE)
        main_notice = SOURCE.split('if (pg == 0 && notice.load() != 0 && notice.load() < normalizedSampleNotice)', 1)[1].split('else if (pg != 0)', 1)[0]
        self.assertIn('text(message, 124, 226, 186, 12, 10,', main_notice)
        self.assertIn('if (status != 3 && !sequenceSelector.load())', main_notice)
    def test_old_overlay_not_on_main(self):
        self.assertIn('if (pg == 1 && !sequenceSelector.load() && notice.load() != 0)', SOURCE)
        self.assertNotIn('if (pg != 0 && pg != 3 && notice.load() != 0)', SOURCE)

if __name__ == '__main__': unittest.main()
