// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/controller_transport.h"
#include <chrono>
#include <vector>

namespace studio {
class ControllerSync {
    using Op = opensampl_controller::Op;
    using Clock = std::chrono::steady_clock;
public:
    ControllerSync(Op begin, Op record, Op commit) : beginOp(begin), recordOp(record), commitOp(commit) {}

    void replace(std::vector<opensampl_controller::Clip> next) {
        records = std::move(next);
        revision = revision % 0x7ffffu + 1;
        retry = {};
        offset = 0;
        confirmed = false;
    }

    bool isConfirmed() const { return confirmed; }

    void acknowledge(uint32_t received) { if (received == revision) confirmed = true; }

    template <typename Send>
    void pump(Clock::time_point now, Send send) {
        using namespace opensampl_controller;
        if (confirmed || !revision || now < retry) return;
        if (offset == 0) {
            send(encode({beginOp, false, (revision << 9) | uint32_t(records.size())}));
            offset = 1;
        }
        for (int packet = 0; packet < 10 && offset <= records.size(); ++packet, ++offset)
            send(encodeClip(revision, unsigned(offset - 1), records[offset - 1], recordOp));
        if (offset > records.size()) {
            send(encode({commitOp, false, revision}));
            offset = 0;
            retry = now + std::chrono::milliseconds(750);
        }
    }

private:
    Op beginOp, recordOp, commitOp;
    uint32_t revision = 0;
    bool confirmed = false;
    size_t offset = 0;
    Clock::time_point retry{};
    std::vector<opensampl_controller::Clip> records;
};
}
