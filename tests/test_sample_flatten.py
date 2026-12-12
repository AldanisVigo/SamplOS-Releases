"""Exercise offline pad rendering with the same envelope and LFO helpers as playback."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class SampleFlattenTests(unittest.TestCase):
    def test_lfo_eq_and_neutral_rerender(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "sample-flatten"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-I", str(ROOT / "src"),
                 "-x", "c++", "-", "-o", str(binary)],
                input=r'''
#include "opensampl/sample_flatten.h"
#include <cassert>
int main() {
    using opensampl_sample_flatten::render;
    using FlattenSettings = opensampl_sample_flatten::Settings;
    using namespace opensampl_sample_lfo;
    const std::vector<float> mono(960, .5f);
    FlattenSettings s;
    s.modShape = Square;
    s.modDepth = 12.f;
    s.modRate = 100.f;
    s.modTarget = Pan;
    const auto pan = render(mono, 48000., 48000, s, 1000);
    assert(pan.size() == mono.size());
    assert(pan[0] == 0.f && pan[1] == .5f);
    assert(pan[600] == .5f && pan[601] == 0.f);
    assert(render(pan, 48000., 48000, FlattenSettings{}, 1000) == pan);

    s.modTarget = Pitch;
    s.modRate = 2.f;
    assert(render(mono, 48000., 48000, s, 1000).size() == mono.size() / 2);

    s = {};
    s.rate = .5f;
    assert(render(mono, 48000., 48000, s, 1000).size() == 2 * mono.size());

    s = {};
    s.eq = {6.f, 6.f, 6.f};
    s.attack = .001f;
    s.release = .001f;
    const auto shaped = render(mono, 48000., 48000, s, 1000);
    assert(shaped.front() == 0.f && shaped[200] > .95f && shaped.back() < .03f);
    assert(render(shaped, 48000., 48000, FlattenSettings{}, 1000) == shaped);
}
''',
                text=True,
                check=True,
            )
            subprocess.run([binary], check=True)
