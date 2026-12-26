// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "surface/leds.h"
#include <array>

namespace opensampl {

struct PadColour {
    const char* name;
    Rgb bright;
};
inline constexpr std::array<PadColour, 9> padColours {{
    {"DEFAULT", {0, 90, 127}},
    {"RED", {127, 0, 0}},
    {"ORANGE", {127, 42, 0}},
    {"YELLOW", {127, 105, 0}},
    {"GREEN", {0, 127, 0}},
    {"TEAL", {0, 127, 85}},
    {"BLUE", {0, 22, 127}},
    {"PURPLE", {82, 0, 127}},
    {"PINK", {127, 0, 65}},
}};

} // namespace opensampl
