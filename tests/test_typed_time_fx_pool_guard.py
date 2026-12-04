"""Regression guard for the typed pad time-FX allocation lifecycle."""
from pathlib import Path
import unittest

SOURCE = Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp'


class TypedTimeFxPoolGuard(unittest.TestCase):
    def test_silent_bus_does_not_reallocate_retired_tail(self):
        source = SOURCE.read_text()
        guard = 'if (!instance && std::abs(left) < 1.0e-5f && std::abs(right) < 1.0e-5f)'
        self.assertIn(guard, source)
        self.assertLess(source.index(guard), source.index('if (candidate.track == -1)', source.index(guard)))

    def test_pool_does_not_steal_active_tails(self):
        source = SOURCE.read_text()
        self.assertIn('if (!instance) continue; // Capacity reached: preserve existing tails.', source)


if __name__ == '__main__':
    unittest.main()
