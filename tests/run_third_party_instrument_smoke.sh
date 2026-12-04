#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Run from the source root on ARM64 Linux, with the SDK Room Keys bundle in
# VST2 Plugins under a disposable storage root.
set -eu
root=${1:?Pass a disposable SamplOS storage root containing the ARM64 Room Keys bundle}
make -j4 all
g++ -std=c++17 -O2 -DNDEBUG -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_USE_CURL=0 \
    -I src -I build/deps/JUCE/modules tests/third_party_instrument_smoke.cpp \
    $(find build/obj -name '*.o' ! -name main.o ! -path '*/desktop/*' | sort) \
    $(pkg-config --libs freetype2 fontconfig alsa libdrm libsystemd) \
    -ldl -pthread -lrt -Wl,-Bstatic -lmp3lame -Wl,-Bdynamic -o build/third-party-instrument-smoke
build/third-party-instrument-smoke "$root"
