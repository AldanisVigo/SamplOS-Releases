// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Single producer (UI) / single consumer (audio) immutable snapshot handoff.
// The UI alone owns and destroys shared_ptrs. The callback only reads raw pointers
// and acknowledges when it has stopped using a previous revision.
#include "opensampl/arrangement_tracks.h"
#include <array>
#include <atomic>
#include <memory>
#include <cstddef>
namespace opensampl_arrangement {
class ArrangementSnapshotMailbox {
public:
    static constexpr size_t capacity=32;
    // UI thread only. Reclaims only revisions strictly older than the one
    // acknowledged by audio. A full queue fails rather than blocking audio.
    bool publish(std::shared_ptr<const Arrangement> snapshot) {
        if (!snapshot) return false;
        const int ack=applied.load(std::memory_order_acquire);
        for (auto& slot:slots) {
            if (slot.value && slot.revision<ack) {
                slot.value.reset(); // UI thread performs destruction
                slot.revision=-1;
            }
        }
        Slot& slot=slots[size_t(nextRevision)%capacity];
        if (slot.value) return false;
        slot.value=std::move(snapshot);
        slot.revision=nextRevision;
        published.store(nextRevision,std::memory_order_release);
        ++nextRevision;
        return true;
    }
    // Audio thread only. Pointer remains valid until a later revision is
    // acknowledged, so callers must acknowledge AFTER switching views.
    const Arrangement* latest() const noexcept {
        const int revision=published.load(std::memory_order_acquire);
        if (revision<0) return nullptr;
        return slots[size_t(revision)%capacity].value.get();
    }
    const Arrangement* atRevision(int revision) const noexcept {
        return revision<0 ? nullptr : slots[size_t(revision)%capacity].value.get();
    }
    int revision() const noexcept { return published.load(std::memory_order_acquire); }
    // Audio thread only. Never acknowledge a revision before switching away
    // from the old view; do not access old view after this call.
    void acknowledge(int revision) noexcept { applied.store(revision,std::memory_order_release); }
    int acknowledgedRevision() const noexcept { return applied.load(std::memory_order_acquire); }
private:
    struct Slot { std::shared_ptr<const Arrangement> value; int revision=-1; };
    std::array<Slot,capacity> slots{};
    std::atomic<int> published{-1};
    std::atomic<int> applied{-1};
    int nextRevision=0;
};
}
