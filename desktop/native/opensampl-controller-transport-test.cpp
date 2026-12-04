// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/controller_transport.h"
#include "opensampl-controller-sync.h"
#include "opensampl/arranger_interaction.h"
#include <cassert>

int main() {
    using namespace opensampl_controller;
    for (const auto op : {Op::Ready, Op::Play, Op::Stop, Op::Exit}) {
        const auto bytes = encode({op});
        const auto decoded = decode(bytes.data(), bytes.size());
        assert(decoded && decoded->op == op && !decoded->playing && decoded->tick == 0);
        assert(!decode(bytes.data(), bytes.size() - 1));
    }
    auto bytes = encode({Op::State, true, maxTick});
    const auto state = decode(bytes.data(), bytes.size());
    assert(state && state->op == Op::State && state->playing && state->tick == maxTick);
    bytes[5]++;
    assert(!decode(bytes.data(), bytes.size()));
    bytes = encode({Op::Play, true, 0});
    assert(!decode(bytes.data(), bytes.size()));

    assert(arrangerPixelsForFader(0) == 16 && arrangerPixelsForFader(127) == 66);
    assert(arrangerPixelsForFader(52) == 33 && arrangerLanesForFader(96) == 2);
    assert(arrangerLanesForFader(0) == 8 && arrangerLanesForFader(64) == 4);
    const auto move = unpackClipMove(packClipMove(23, -2, true));
    assert(move && move->selection == 23 && move->delta == -2 && move->acrossTracks);
    assert(!unpackClipMove(packClipMove(0, 1, false)));
    const auto mixer = unpackMixerEdit(packMixerEdit(30, MixerAction::Pan, 99));
    assert(mixer && mixer->track == 30 && mixer->action == MixerAction::Pan && mixer->value == 99);
    assert(!unpackMixerEdit(1u << 14));

    using namespace opensampl_arranger;
    assert(cursorBarAfterTurn(255, 3) == 255);
    assert(cursorBarAfterTurn(4, -2) == 2);
    assert(trackAfterTurn(2, 5, 32) == 3);
    assert(trackAfterTurn(0, -1, 32) == 0);
    constexpr int bar = 4096;
    assert(grabbedClipPosition(6, bar, 513) == 6 * bar + 513);
    const std::array<Clip,5> overlap{{
        {0, 0, 0, 8000},
        {0, 0, 4070, 80},
        {0, 1, 4122, 100},
        {1, 0, 4096, 80},
        {0, 0, 8192, 100}
    }};
    const auto clipIndex = [&](const auto& it) { return uint64_t(it - overlap.begin()) + 1; };
    assert(clipAtBar(overlap.begin(), overlap.end(), 0, bar, bar, clipIndex) == 3);
    assert(clipAtBar(overlap.begin(), overlap.end(), 1, bar, bar, clipIndex) == 4);
    assert(clipAtBar(overlap.begin(), overlap.end(), 0, 3 * bar, bar, clipIndex) == 0);
    const auto placement = unpackClipPlacement(packClipPlacement(256, 31, 255));
    assert(placement && placement->selection == 256 && placement->track == 31 && placement->bar == 255);
    assert(!unpackClipPlacement(1u << 21));

    SnapshotReceiver receiver;
    assert(receiver.begin((7u << 9) | 2));
    const auto first = encodeClip(7, 0, {3, 1, 4096, 8192});
    const auto item = decodeClip(first.data(), first.size());
    assert(item && receiver.add(*item));
    assert(!receiver.commit(7));
    const auto second = encodeClip(7, 1, {6, 0, 0, 4096});
    assert(receiver.add(*decodeClip(second.data(), second.size())));
    const auto complete = receiver.commit(7);
    assert(complete && complete->count == 2 && complete->clips[0].position == 4096);
    assert(!receiver.commit(8));

    const auto note = encodeClip(3, 1, {127, 110, 192, 64, 92}, Op::Note);
    const auto event = decodeClip(note.data(), note.size(), Op::Note);
    assert(event && event->clip.track == 127 && event->clip.kind == 110 && event->clip.velocity == 92);
    assert(!decodeClip(note.data(), note.size()));

    studio::ControllerSync sender(Op::Begin, Op::Clip, Op::Commit);
    sender.replace({{3, 0, 4096, 2048}});
    const auto now = std::chrono::steady_clock::now();
    uint32_t acknowledged = 0;
    int deliveries = 0;
    const auto consume = [&](const auto& packet) {
        ++deliveries;
        if (const auto message = decode(packet.data(), packet.size())) {
            if (message->op == Op::Begin) assert(receiver.begin(message->tick));
            if (message->op == Op::Commit && receiver.commit(message->tick)) acknowledged = message->tick;
        } else if (const auto clip = decodeClip(packet.data(), packet.size()); clip && deliveries > 3) {
            assert(receiver.add(*clip));
        }
    };
    sender.pump(now, consume);
    assert(deliveries == 3 && acknowledged == 0);
    sender.pump(now + std::chrono::seconds(1), consume);
    assert(deliveries == 6 && acknowledged && receiver.commit(acknowledged)->clips[0].position == 4096);
    sender.acknowledge(acknowledged);
    sender.pump(now + std::chrono::seconds(2), consume);
    assert(deliveries == 6);
}
