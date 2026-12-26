import pathlib, unittest
from opensampl_source import read_app_sources
src = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
class ArrangerFadeLegend283(unittest.TestCase):
    def test_k2_follow_k3_length(self):
        self.assertIn('controls[1] = arrangerFollowPlayhead.load()',src)
        self.assertIn('controls[2] = activeClip ? (stretch ? "K3 STRETCH END" : "K3 TRIM END")',src)
    def test_fade_controls_labeled(self):
        self.assertIn('controls[0] = "K1 FADE IN"; shifted[0] = "S: FADE OUT";',src)
        self.assertIn('shifted[2] = stretch ? "S: STRETCH START" : "S: TRIM START";',src)
    def test_fade_lines_drawn(self):
        self.assertIn('if (c.fadeIn > 0)',src)
        self.assertIn('if (c.fadeOut > 0)',src)
        self.assertIn('g.drawLine(a, ya, b, yb, 1.4f)',src)
