// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/external_knob_fx.h"
#include "opensampl/arranger_routing.h"
#include <memory>

namespace opensampl {

struct KnobFxState {
    opensampl_knob_fx::ExternalFx externalKnobFx;
    std::array<std::atomic<int64_t>, opensampl_knob_fx::knobCount> knobFxSettings {{opensampl_knob_fx::master << 8,
        opensampl_knob_fx::master << 8, opensampl_knob_fx::master << 8}};
    std::array<opensampl_knob_fx::ExternalFx::KnobParameters, opensampl_knob_fx::knobCount>
        knobFxParameters {};
    std::shared_ptr<const opensampl_knob_fx::Timeline> knobFxPlayback =
        std::make_shared<const opensampl_knob_fx::Timeline>();
    std::atomic<bool> knobFxOpen {false}, knobFxEditing {false}, knobFxParamEditing {false};
    std::atomic<unsigned> knobFxTouched {0};
    opensampl_knob_fx::StereoBank knobFxMaster {}, knobFxPads {};
    std::array<opensampl_knob_fx::StereoBank, opensampl_routing::tracks> knobFxTrackPads {};
    std::array<std::array<unsigned, opensampl_knob_fx::knobCount>, opensampl_routing::tracks> knobFxTrackTail {};
    uint32_t knobFxTailTracks = 0;
    std::array<opensampl_knob_fx::Setting, opensampl_knob_fx::knobCount> knobFxPrevious {};
    std::array<int, opensampl_knob_fx::knobCount> knobFxReleaseBlocks {};
    opensampl_knob_fx::Take knobFxPending;
    opensampl_knob_fx::Timeline knobFxStaged;
    size_t knobFxPointsRemaining = 0, knobFxTakesRemaining = 0;

    std::atomic<bool> knobFxRecording {false};
    bool knobFxDelete = false, knobFxFull = false, knobFxLaneSelected = false;
    bool knobFxEditorFromLane = false;

    int knobFxSelected = 0, knobFxTake = -1, knobFxPoint = 0;
    int64_t knobFxLastTick = 0;
};

} // namespace opensampl
