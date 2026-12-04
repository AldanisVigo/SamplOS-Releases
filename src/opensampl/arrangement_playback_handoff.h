// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Control-thread-only transport handoff. Commands are consumed on audio callback.
#include "opensampl/arrangement_callback_bridge.h"
#include <cmath>
namespace opensampl_arrangement {
inline bool queuePlayAtTempo(ArrangementCallbackBridge& bridge, double bpm) {
    if (!std::isfinite(bpm) || bpm < 20.0 || bpm > 400.0) return false;
    // Two commands must fit before enqueueing either: avoid playing at stale tempo.
    if (bridge.commands.freeSlots() < 2) return false;
    return bridge.submit({TransportCommandType::Tempo, 0, bpm}) &&
           bridge.submit({TransportCommandType::Play});
}
inline bool queueStoppedHandoff(ArrangementCallbackBridge& bridge, double bpm) {
    if (!std::isfinite(bpm) || bpm < 20.0 || bpm > 400.0) return false;
    if (bridge.commands.freeSlots() < 2) return false;
    return bridge.submit({TransportCommandType::Stop}) &&
           bridge.submit({TransportCommandType::Tempo, 0, bpm});
}
}
