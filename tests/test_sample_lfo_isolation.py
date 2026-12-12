"""Exercise independent LFO phases in the Arranger's sample renderer."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class SampleLfoIsolationTests(unittest.TestCase):
    def test_free_phase_stays_with_its_pad_and_sequence(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "lfo-isolation"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-Isrc",
                 "-x", "c++", "-", "-o", str(binary)], cwd=ROOT, text=True, check=True, input=r'''
#include "opensampl/arrangement_drum_renderer.h"
#include <cassert>
int main() {
    using namespace opensampl_arrangement;
    using namespace opensampl_sample_lfo;
    auto renderer = std::make_unique<DrumRenderer>();
    renderer->setSampleRate(8000);
    Arrangement arrangement;
    for (int i = 0; i < 4; ++i) {
        Track track;
        track.id = i;
        arrangement.tracks.push_back(track);
        auto pad = std::make_shared<DrumSample>();
        pad->sampleRate = 8000;
        pad->stereo.assign(8192, .25f);
        pad->attack = 0.f;
        pad->sustain = 1.f;
        pad->loop = true;
        pad->sourcePattern = i == 2 ? 1 : 0;
        pad->sourcePad = i == 2 ? 0 : i;
        pad->modShape = Square;
        pad->modRate = 2.f;
        pad->modDepth = i == 3 ? 0.f : 12.f;
        pad->modTarget = Pan;
        pad->modFree = true;
        renderer->assign(i, 60, pad);
    }
    const auto note = [&](int track) {
        Event event;
        event.kind = EventKind::NoteOn;
        event.trackId = track;
        event.pitch = 60;
        event.velocity = 127;
        renderer->trigger(event);
    };
    std::array<std::array<float, 2>, 64> buses {};
    note(0);
    for (int frame = 0; frame < 2100; ++frame) {
        buses = {};
        renderer->nextBuses(arrangement, buses);
    }
    note(1);
    note(2);
    note(3);
    buses = {};
    renderer->nextBuses(arrangement, buses);
    assert(buses[0][0] > 0.f && buses[0][1] == 0.f);
    assert(buses[1][0] == 0.f && buses[1][1] > 0.f);
    assert(buses[2][0] == 0.f && buses[2][1] > 0.f);
    assert(buses[3][0] > 0.f && buses[3][0] == buses[3][1]);
}
''')
            subprocess.run([binary], check=True)
