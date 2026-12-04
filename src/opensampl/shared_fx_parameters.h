// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>

namespace opensampl_fx {
// Keep storage and automation IDs stable while showing curves with their bands.
inline int stepEq6Parameter(int current, int delta) {
    constexpr std::array order {0, 1, 2, 18, 3, 4, 5, 6, 7, 8,
                                9, 10, 11, 12, 13, 14, 15, 16, 17, 19};
    constexpr int count = int(order.size());
    const auto at = std::find(order.begin(), order.end(), current);
    const int position = at == order.end() ? 0 : int(at - order.begin());
    return order[(position + delta % count + count) % count];
}

// Canonical parameter metadata for the pad FX catalog.
// Shared by mixer views; do not define independent parameter lists per bus.
inline int parameterCount(int type) {
    switch (type) {
        case 4: return 7; // threshold, ratio, makeup, attack, release
        case 5: return 5; // type, tone, output
        case 6: return 6; // attack amount/duration, sustain amount/duration
        case 11: return 3; // ceiling, release
        case 12: return 3; // rate, depth
        case 13: return 5; // decay, predelay, damping, stereo width
        case 14: return 5; // time, feedback, stereo spread
        case 17: return 3; // amount, mix, detector frequency
        case 15: return 20; // six bands: frequency, gain, Q; edge curve types
        default: return 2;
    }
}
inline const char* parameterLabel(int type, int index) {
    if (type == 15 && index >= 18) return "CURVE";
    if (type == 15) { static const char* names[]={"FREQ","GAIN","Q"}; return names[index%3]; }
    if (index == 1) return "MIX";
    switch (type) {
        case 4: { static const char* a[]={"THRESHOLD","MIX","RATIO","MAKEUP","ATTACK","RELEASE","KNEE"}; return a[std::clamp(index,0,6)]; }
        case 5: { static const char* a[]={"DRIVE","MIX","TYPE","TONE","OUTPUT"}; return a[std::clamp(index,0,4)]; }
        case 6: { static const char* a[]={"ATTACK","MIX","ATTACK TIME","SUSTAIN","SUSTAIN TIME","OUTPUT"}; return a[std::clamp(index,0,5)]; }
        case 11: { static const char* a[]={"CEILING","MIX","RELEASE"}; return a[std::clamp(index,0,2)]; }
        case 12: { static const char* a[]={"RATE","MIX","DEPTH"}; return a[std::clamp(index,0,2)]; }
        case 13: { static const char* a[]={"DECAY","MIX","PREDELAY","DAMPING","WIDTH"}; return a[std::clamp(index,0,4)]; }
        case 14: { static const char* a[]={"TIME","MIX","FEEDBACK","SPREAD","TONE"}; return a[std::clamp(index,0,4)]; }
        default: return index == 0 ? "AMOUNT" : "MIX";
    }
}
} // namespace opensampl_fx
