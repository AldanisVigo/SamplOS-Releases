// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/opensampl_app.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/shared_fx_catalog.h"
#include "opensampl/shared_fx_selection.h"

namespace opensampl_surface {

namespace routing = opensampl_routing;
inline constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

inline int padLinkChoice(int pad, int target) {
    return target < 0 ? 0 : target + (target < pad ? 1 : 0);
}

inline int stepArrangerMixerChannel(int channel, int delta) {
    return routing::channelAt(std::clamp(routing::position(channel) + delta, 0, routing::lastMixerChannel));
}

inline int nextArrangerMixerChannel(int channel) {
    return routing::channelAt((routing::position(channel) + 1) % (routing::lastMixerChannel + 1));
}

inline void selectArrangerInsert(std::atomic<int>& type, std::atomic<bool>& bypass,
                          std::atomic<float>& mix, int next) {
    if (type.load() != next && next == int(opensampl_input_fx::Type::Eq6))
        mix.store(1.f);
    bypass.store(next == 0);
    type.store(next);
}

inline void initializeAdvancedInsert(int previous, int next, std::atomic<float>& amount,
                              std::atomic<float>& mix, std::atomic<float>* controls) {
    if (previous == next || !opensampl_fx::isAdvancedArrangerEffect(next)) return;
    const auto defaults = opensampl_fx::defaultAdvancedControls(next);
    for (size_t i = 0; i < defaults.size(); ++i) controls[i].store(defaults[i]);
    amount.store(next == opensampl_fx::arrangerTapeEffect ? opensampl_fx::tapeDefaultDrive :
                 opensampl_fx::isAdvancedDelay(next) ? .475f : .5f);
    const bool modulation = next >= opensampl_fx::arrangerFlangerEffect && next <= opensampl_fx::arrangerPhaserEffect;
    mix.store(opensampl_fx::isAdvancedDelay(next) ? .22f :
              (next == opensampl_fx::arrangerDoublerEffect || next == opensampl_fx::arrangerHarmonizerEffect || next == opensampl_fx::arrangerConvolutionEffect) ? .35f : modulation ? .5f : 1.f);
}

} // namespace opensampl_surface
