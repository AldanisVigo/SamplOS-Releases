import unittest
from pathlib import Path
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class LevelsPlayheadMemoryTests(unittest.TestCase):
    def test_shared_main_and_levels_transport_strip(self):
        self.assertIn("if (pg == 0 || pg == 9) {\n        const int pattern =", SOURCE)
        self.assertIn("const int position = std::clamp(midiTick.load(std::memory_order_relaxed), 0, totalMicro - 1);", SOURCE)
        self.assertIn("sequenceBars[size_t(pattern)].load()", SOURCE)

    def test_reentry_preserves_mode(self):
        self.assertIn("levelsSourcePad.store(selectedPad.load());\n            page.store(9);", SOURCE)
        self.assertIn("levelsReturnPage != 0 && usesArrangerPlayback(levelsReturnPage)", SOURCE)
        self.assertIn("levelsFromArranger.store(arrangerSource);", SOURCE)
        self.assertNotIn("levelsSourcePad.store(selectedPad.load()); levelsMode.store(0); page.store(9);", SOURCE)

    def test_arranger_playback_survives_16_levels_page(self):
        self.assertIn("if (currentPage == 9) return levelsFromArranger.load(std::memory_order_relaxed);", SOURCE)
        self.assertIn("if (activePage != 9 && !(activePage == 5 && browserReturnPage == 9))", SOURCE)

    def test_closing_levels_restores_the_originating_screen(self):
        self.assertIn('page.store(levelsReturnPage);', SOURCE)
        self.assertIn('levelsReturnInstrumentPage = instrumentPage.exchange(0);', SOURCE)
        self.assertIn('instrumentPage.store(levelsReturnInstrumentPage);', SOURCE)
        self.assertNotIn('for (auto& heldPad : levelsPadHeld) heldPad.store(false, std::memory_order_release);\n                page.store(0);', SOURCE)

    def test_shift_cycles_modes(self):
        self.assertIn("levelsMode.store((levelsMode.load() + 1) % levelsModeCount);", SOURCE)

if __name__ == "__main__":
    unittest.main()
