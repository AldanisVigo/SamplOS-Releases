"""Verify that an aligned export publishes one complete set of float WAVs."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class AlignedExportTests(unittest.TestCase):
    def test_leading_silence_headroom_and_staging(self):
        with tempfile.TemporaryDirectory() as path:
            folder = Path(path)
            compiler = os.environ.get("CXX", "c++")
            probe = subprocess.run([compiler, "-E", "-x", "c++", "-"],
                                   input="#include <lame/lame.h>\n", text=True, capture_output=True)
            if probe.returncode:
                self.skipTest("LAME headers unavailable")
            binary = folder / "test-export"
            subprocess.run(
                [compiler, "-std=c++17", "-Isrc", "-x", "c++", "-", "src/opensampl/mix_export.cpp",
                 "-lmp3lame", "-o", str(binary)], cwd=ROOT, text=True, check=True, input=r'''
#include "opensampl/mix_export.h"
#include <cassert>
int main(int argc, char** argv) {
    assert(argc == 2);
    using opensampl_export::AlignedWriter;
    AlignedWriter writer;
    AlignedWriter::Channels channels {};
    channels[0] = channels[1] = channels[AlignedWriter::returnBase] = true;
    assert(writer.open(argv[1], "Canceled", 44100, 3, 2, channels));
    writer.discard();
    assert(writer.open(argv[1], "Aligned", 44100, 3, 2, channels));
    writer.start();
    const int32_t master[] = {1073741824, -1073741824, 0, 0};
    writer.clearBlock();
    writer.tap(0, 0, 1.5f, -1.25f);
    writer.tap(AlignedWriter::returnBase, 1, .25f, .5f);
    assert(writer.push(master, 2));
    assert(writer.drain());
    writer.clearBlock();
    writer.tap(1, 0, .75f, .25f);
    assert(writer.push(master, 1));
    assert(writer.finish());
    writer.discard();
}
''')
            subprocess.run([binary, path], check=True)
            self.assertFalse((folder / "Canceled").exists())
            self.assertFalse(list(folder.glob(".samplos-tracks-*")))
            samples = {}
            for wav in (folder / "Aligned").glob("*.wav"):
                data = wav.read_bytes()
                self.assertEqual(struct.unpack_from("<HHI", data, 20), (3, 2, 44100))
                self.assertEqual(struct.unpack_from("<I", data, 40), (24,))
                samples[wav.name] = list(struct.iter_unpack("<ff", data[44:]))
            self.assertEqual(samples, {
                "Track 01.wav": [(1.5, -1.25), (0., 0.), (0., 0.)],
                "Track 02.wav": [(0., 0.), (0., 0.), (.75, .25)],
                "Return 1.wav": [(0., 0.), (.25, .5), (0., 0.)],
                "Stereo Reference.wav": [(.5, -.5), (0., 0.), (.5, -.5)],
            })
