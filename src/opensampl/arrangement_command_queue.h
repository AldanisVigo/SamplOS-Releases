// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Single-producer (UI), single-consumer (audio callback) bounded command queue.
// No allocation, locking or blocking in the audio callback.
#include <array>
#include <atomic>
#include <cstdint>
#include "opensampl/arrangement_transport.h"
namespace opensampl_arrangement {
enum class TransportCommandType : uint8_t { Play, Pause, Stop, Seek, Tempo };
struct TransportCommand {
    TransportCommandType type=TransportCommandType::Pause;
    int64_t frame=0;
    double tempo=120.0;
};
class ArrangementCommandQueue {
public:
    static constexpr unsigned capacity=64;
    unsigned freeSlots() const {
        const unsigned w=write.load(std::memory_order_acquire);
        const unsigned r=read.load(std::memory_order_acquire);
        return capacity - (w-r);
    }
    bool push(const TransportCommand& command) {
        const unsigned w=write.load(std::memory_order_relaxed);
        if (w-read.load(std::memory_order_acquire)>=capacity) return false;
        commands[w%capacity]=command;
        write.store(w+1,std::memory_order_release);
        return true;
    }
    bool pop(TransportCommand& command) {
        const unsigned r=read.load(std::memory_order_relaxed);
        if (r==write.load(std::memory_order_acquire)) return false;
        command=commands[r%capacity];
        read.store(r+1,std::memory_order_release);
        return true;
    }
    void drain(ArrangementTransport& transport) {
        TransportCommand command;
        while(pop(command)) {
            switch(command.type) {
                case TransportCommandType::Play: transport.play(); break;
                case TransportCommandType::Pause: transport.pause(); break;
                case TransportCommandType::Stop: transport.stop(); break;
                case TransportCommandType::Seek: transport.seek(command.frame); break;
                case TransportCommandType::Tempo: transport.setBpm(command.tempo); break;
            }
        }
    }
private:
    std::array<TransportCommand,capacity> commands{};
    std::atomic<unsigned> write{0},read{0};
};
} // namespace opensampl_arrangement
