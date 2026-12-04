// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Callback-ready buffer adapter for ArrangementTransport. Audio-thread owned.
// This does not replace the device callback until the host wires it into render().
#include "opensampl/arrangement_transport.h"
#include "opensampl/arrangement_command_queue.h"
#include "opensampl/arrangement_snapshot_mailbox.h"
#include "opensampl/arrangement_pad_kit.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace opensampl_arrangement {
class ArrangementCallbackBridge {
public:
    using MasterProcessor = void (*)(void*, float&, float&);
    void setMasterProcessorWhileStopped(MasterProcessor processor, void* context) noexcept {
        masterProcessor=processor; masterContext=context;
    }
    ArrangementTransport transport;
    ArrangementCommandQueue commands;
    ArrangementSnapshotMailbox snapshots;
    // Control thread only; bounded outstanding revisions, reclaimed by UI after audio acknowledgment.
    bool publishArrangement(std::shared_ptr<const Arrangement> snapshot) {
        return snapshots.publish(std::move(snapshot));
    }
    // Control thread only. Publish immutable kit without touching audio-owned maps.
    void publishDrumKit(std::shared_ptr<const DrumKitMap> kit) {
        std::atomic_store_explicit(&pendingDrumKit,std::move(kit),std::memory_order_release);
    }
    void publishSourceDrumKit(std::shared_ptr<const DrumRenderer::SourceKitMap> kit) {
        std::atomic_store_explicit(&pendingSourceDrumKit,std::move(kit),std::memory_order_release);
    }
    // UI thread submits transport changes; audio callback consumes them.
    bool submit(const TransportCommand& command) { return commands.push(command); }
    explicit ArrangementCallbackBridge(int rate=48000):transport(rate){}
    // Exclusive arrangement owner: replaces the output instead of layering over
    // legacy Song playback. Call only from the audio thread. This is the safe
    // path when the host switches ownership from the legacy sequencer.
    // Always clears the buffer, including while paused or stopped.
    void renderExclusiveInt32(int32_t* output,int frames,float gain=1.f) {
        if (!output || frames<=0) return;
        const int revision=snapshots.revision();
        if(revision!=appliedRevision) {
            transport.setArrangementView(snapshots.atRevision(revision));
            appliedRevision=revision;
            snapshots.acknowledge(revision);
        }
        auto kit=std::atomic_load_explicit(&pendingDrumKit,std::memory_order_acquire);
        if(kit!=appliedDrumKit) {
            transport.audioMixer().drumKits().setKitSnapshot(kit);
            appliedDrumKit=std::move(kit);
        }
        auto sourceKit=std::atomic_load_explicit(&pendingSourceDrumKit,std::memory_order_acquire);
        if (sourceKit!=appliedSourceDrumKit) {
            transport.audioMixer().drumKits().setSourceKitSnapshot(sourceKit);
            appliedSourceDrumKit=std::move(sourceKit);
        }
        commands.drain(transport);
        std::fill_n(output,size_t(frames)*2,int32_t(0));
        mixIntoInt32(output,frames,gain);
    }
    // Accumulate into an existing signed 32-bit interleaved stereo buffer.
    // Existing sampler output is preserved; hard-clips only at final conversion.
    void mixIntoInt32(int32_t* output,int frames,float gain=1.f) {
        if(!output || frames<=0)return;
        int done=0;
        while(done<frames){
            const int n=std::min(frames-done,chunkFrames);
            if (transport.isPlaying()) transport.process(scratch.data(),n);
            else std::fill_n(scratch.data(),size_t(n)*2,0.f);
            for (int frame=0;frame<n;++frame) {
                float& left=scratch[size_t(frame)*2];
                float& right=scratch[size_t(frame)*2+1];
                if (masterProcessor) masterProcessor(masterContext,left,right);
            }
            for(int i=0;i<n*2;++i){
                const size_t dst=size_t(done)*2+size_t(i);
                const double base=double(output[dst])/2147483648.0;
                const double mixed=std::clamp(base+double(scratch[size_t(i)])*gain,-1.0,1.0-1.0/2147483648.0);
                output[dst]=int32_t(std::llround(mixed*2147483648.0));
            }
            done+=n;
        }
    }
private:
    MasterProcessor masterProcessor=nullptr;
    void* masterContext=nullptr;
    int appliedRevision=-1;
    std::shared_ptr<const DrumKitMap> pendingDrumKit;
    std::shared_ptr<const DrumKitMap> appliedDrumKit;
    std::shared_ptr<const DrumRenderer::SourceKitMap> pendingSourceDrumKit;
    std::shared_ptr<const DrumRenderer::SourceKitMap> appliedSourceDrumKit;
    static constexpr int chunkFrames=128;
    std::array<float,chunkFrames*2> scratch{};
};
}
