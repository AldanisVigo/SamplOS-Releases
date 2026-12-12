"""Check track/offset preservation and atomic conflict handling for Multi Copy."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class ArrangerGroupCopyTests(unittest.TestCase):
    def test_group_copy_preserves_clips_and_rejects_collisions(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "group-copy"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-Isrc",
                 "-x", "c++", "-", "-o", str(binary)], cwd=ROOT, text=True, check=True, input=r'''
#include "opensampl/playlist.h"
#include <cassert>
#include <sstream>

int main() {
    using namespace opensampl_playlist;
    Playlist playlist;
    Clip pattern;
    pattern.track = 3;
    pattern.position = 4096;
    pattern.length = pattern.sourceLength = pattern.loopLength = 4096;
    pattern.source = "2";
    const auto first = playlist.add(pattern);
    Clip audio = pattern;
    audio.kind = Kind::Audio;
    audio.track = 6;
    audio.position += 576;
    audio.source = "Vocal.wav";
    audio.sourceOffset = 16;
    audio.sourceLength = 8192;
    audio.fadeIn = 48;
    audio.gain = .8f;
    audio.playbackRate = .8;
    const auto second = playlist.add(audio);
    Clip block = audio;
    block.position = 16960;
    const auto blocker = playlist.add(block);

    auto serialise = [&] {
        std::ostringstream stream;
        assert(playlist.save(stream));
        return stream.str();
    };
    const auto before = serialise();
    assert(playlist.duplicateGroup({second, first}, 16384).empty());
    assert(playlist.duplicateGroup({first, first}, 24576).empty());
    assert(playlist.duplicateGroup({first, 999}, 24576).empty());
    assert(playlist.duplicateGroup({first}, INT64_MAX).empty());
    assert(serialise() == before);

    const auto copied = playlist.duplicateGroup({second, first}, 24576);
    assert(copied.size() == 2 && copied[0] == blocker + 1);
    const auto* p = playlist.find(copied[0]);
    const auto* a = playlist.find(copied[1]);
    assert(p && p->source == pattern.source && p->track == 3 && p->position == 24576);
    assert(a && a->kind == Kind::Audio && a->track == 6 && a->position == 25152);
    assert(a->sourceOffset == audio.sourceOffset && a->fadeIn == audio.fadeIn &&
           a->playbackRate == audio.playbackRate && a->gain == audio.gain);
    assert(playlist.find(first)->position == 4096 && playlist.find(second)->position == 4672);
}
''')
            subprocess.run([binary], check=True)
