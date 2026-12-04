#!/bin/bash
set -euo pipefail
delivery="$(cd "$(dirname "$0")" && pwd)"
source_root="${1:-$(cd "$delivery/../.." && pwd)}"
modules="${2:-$source_root/build/deps/JUCE}/modules"
objects="$source_root/build/desktop/obj"
bundle="$source_root/build/desktop/OpenSampl Desktop.app"
mkdir -p "$objects"
flags=(-I"$modules" -I"$source_root/src" -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
       -DJUCE_STANDALONE_APPLICATION=1 -DJUCE_USE_CURL=0 -DJUCE_USE_WEBP=0
       -DNDEBUG -O0)
sources=(juce_core/juce_core.mm juce_core/juce_core_CompilationTime.cpp
         juce_core/juce_core_zlib.c juce_events/juce_events.mm
         juce_audio_basics/juce_audio_basics.mm juce_audio_devices/juce_audio_devices.mm
         juce_data_structures/juce_data_structures.mm
         juce_graphics/juce_graphics.mm juce_graphics/juce_graphics_Harfbuzz.cpp
         juce_graphics/juce_graphics_Sheenbidi.c juce_graphics/juce_graphics_lunasvg.c
         juce_graphics/juce_graphics_libpng.c juce_graphics/juce_graphics_libjpg_1.c
         juce_graphics/juce_graphics_libjpg_2.c juce_graphics/juce_graphics_libjpg_3.c
         juce_gui_basics/juce_gui_basics.mm juce_gui_basics/juce_gui_basics_2.cpp
         juce_gui_basics/juce_gui_basics_3.cpp juce_gui_basics/juce_gui_basics_4.cpp
         juce_gui_basics/juce_gui_basics_5.cpp)
files=()
for unit in "${sources[@]}"; do
    object="$objects/${unit##*/}.o"
    files+=("$object")
    if [[ "$unit" == *.c ]]; then
        xcrun clang "${flags[@]}" -c "$modules/$unit" -o "$object"
    else
        xcrun clang++ -std=c++17 "${flags[@]}" -c "$modules/$unit" -o "$object"
    fi
done
mkdir -p "$bundle/Contents/MacOS"
xcrun clang++ -std=c++17 "${flags[@]}" "$delivery/opensampl-desktop.cpp" "${files[@]}" \
    -framework Cocoa -framework Foundation -framework IOKit -framework Security \
    -framework QuartzCore -framework CoreGraphics -framework CoreText \
    -framework CoreAudio -framework CoreMIDI -framework AudioToolbox -framework Accelerate \
    -framework ImageIO -framework UniformTypeIdentifiers -weak_framework Metal \
    -weak_framework MetalKit -o "$bundle/Contents/MacOS/OpenSampl Desktop"
cat > "$bundle/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>OpenSampl Desktop</string>
<key>CFBundleIdentifier</key><string>org.opensampl.desktop.prototype</string>
<key>CFBundleName</key><string>OpenSampl Desktop</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>0.1.0</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
codesign --force --sign - "$bundle"
