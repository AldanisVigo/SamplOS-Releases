// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/arrangement_playback_handoff.h"
#include "opensampl/opensampl_app.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <limits>
#include <cctype>

std::string OpenSamplApp::command(const std::string& action, const std::string& argument, Hardware&) {
    if (sdDiskPaused.load(std::memory_order_acquire)) return "ERR SD card access is active";
    if ((mixExportRequested.load() || mixExportActive.load()) && action != "os-export-status") {
        if (action == "os-stop") {
            mixExportCancel.store(true, std::memory_order_release);
            return "OK cancel requested";
        }
        return "ERR audio export in progress";
    }
    const auto files = std::atomic_load(&browserFiles);
    if (action == "os-midi") {
        std::istringstream args(argument);
        std::string op; args >> op;
        std::lock_guard<std::mutex> lock(editMutex);
        auto& e=midiEditor;
        struct PublishOnExit {
            OpenSamplApp* app;
            ~PublishOnExit() { app->publishMidi(); }
        } publish {this};
        if(op=="add") {int lane,pitch,start,length,velocity;
            if(!(args>>lane>>pitch>>start>>length>>velocity)) return "ERR add lane pitch tick length velocity";
            return "OK note " + std::to_string(e.add(lane,pitch,start,length,velocity,activePattern.load()));
        }
        if(op=="select") {int id; if(!(args>>id)) return "ERR select id"; e.selectOne(id); return "OK";}
        if(op=="region") {int a,b,lo,hi;if(!(args>>a>>b>>lo>>hi)) return "ERR region start end low high";e.selectRegion(a,b,lo,hi);return "OK";}
        if(op=="all") {for(auto& n:e.notes)n.selected=true;return "OK";}
        if(op=="clear-selection") {e.clearSelection();return "OK";}
        if(op=="copy") {e.copy();return "OK copied " + std::to_string(e.clipboard.size());}
        if(op=="paste") {e.paste(e.playhead);return "OK";}
        if(op=="playhead") {int tick;if(!(args>>tick))return "ERR playhead tick";e.playhead=std::max(0,tick);gridCursor.store(e.playhead);return "OK";}
        if(op=="nudge") {int ticks;if(!(args>>ticks))return "ERR nudge ticks";e.nudge(ticks);return "OK";}
        if(op=="resize") {int ticks;if(!(args>>ticks))return "ERR resize ticks";e.resize(ticks);return "OK";}
        if(op=="velocity") {int v;if(!(args>>v))return "ERR velocity 1..127";e.setVelocity(v);return "OK";}
        if(op=="strum") {int ticks,down=0;if(!(args>>ticks))return "ERR strum ticks [descending]";args>>down;e.strum(ticks,down!=0);return "OK";}
        if(op=="flip") {std::string axis;args>>axis;if(axis!="x"&&axis!="y"&&axis!="xy")return "ERR flip x|y|xy";e.flip(axis=="x"?midi_grid::Flip::X:axis=="y"?midi_grid::Flip::Y:midi_grid::Flip::XY);return "OK";}
        if(op=="chop") {int division;if(!(args>>division)||!midi_grid::Editor::grid(division))return "ERR chop 4|8|16|32|64";e.chop(division);return "OK";}
        if (op == "quantize") {
            std::string label;
            if (!(args >> label)) return "ERR quantize division";
            for (const int division : midi_grid::recordDivisions) {
                const auto choice = division ? std::to_string(midi_grid::divisionLabel(division)) +
                    (division < 0 ? "T" : "") : "0";
                if (label == choice) { setRecordGridTicks(division); return "OK"; }
            }
            return "ERR quantize division";
        }
        if(op=="key") {int root,scale;if(!(args>>root>>scale)||root<0||root>11||scale<0||scale>4)return "ERR key root(0..11) scale(0..4)";e.key=root;e.scale=static_cast<midi_grid::Scale>(scale);return "OK";}
        if(op=="randomize") {unsigned seed;int pitch,velocity,timing;if(!(args>>seed>>pitch>>velocity>>timing)||pitch<0||velocity<0||timing<0||pitch>127||velocity>127||timing>256)return "ERR randomize seed pitchRange velocityRange timingRange";e.randomize(seed,pitch,velocity,timing);return "OK";}
        if(op=="undo")return e.undo()?"OK":"ERR empty";
        if(op=="redo")return e.undo(true)?"OK":"ERR empty";
        if(op=="delete") {e.eraseSelected();return "OK";}
        if(op=="mode") {std::string mode;args>>mode;if(mode!="drum"&&mode!="piano")return "ERR mode drum|piano";gridMode.store(mode=="piano");return "OK";}
        if(op=="status")return "OK notes="+std::to_string(e.notes.size())+" playhead="+std::to_string(e.playhead);
        return "ERR midi operation";
    }
    if (action == "os-bank") {
        if (argument.size() != 1) return "ERR bank A..H";
        const char ch = char(std::toupper(static_cast<unsigned char>(argument[0])));
        if (ch < 'A' || ch > 'H') return "ERR bank A..H";
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        if (page.load() == 3 && !arrangerMixerOpen.load() &&
            !std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]))
            selectPadMixerPad((ch - 'A') * 16);
        else { activeBank.store(ch - 'A'); selectedPad.store((ch - 'A') * 16); }
        return std::string("OK bank ") + ch;
    }
    if (action == "os-arrangement-owner") {
        // Explicit diagnostic switch only. Never change owners during transport,
        // capture or recording: the audio callback owns voices and transport.
        if (argument != "legacy" && argument != "arrangement")
            return "ERR usage: os-arrangement-owner legacy|arrangement";
        if (playing.load(std::memory_order_acquire) || recording.load(std::memory_order_acquire)
            || captureState.load(std::memory_order_acquire) != 0)
            return "ERR stop playback and capture before changing owner";
        if (argument == "arrangement") {
            if (!typedArrangementSyncOk.load(std::memory_order_acquire)
                || arrangementBridge.snapshots.revision() <= 0)
                return "ERR no valid arrangement snapshot";
            if (!opensampl_arrangement::queueStoppedHandoff(arrangementBridge, double(bpm.load(std::memory_order_acquire))))
                return "ERR arrangement command queue full or invalid tempo";
            stopGeneration.fetch_add(1, std::memory_order_release);
            typedArrangementEnabled.store(true, std::memory_order_release);
            return "OK owner=arrangement (experimental)";
        }
        if (!arrangementBridge.submit({opensampl_arrangement::TransportCommandType::Stop}))
            return "ERR arrangement command queue full";
        typedArrangementEnabled.store(false, std::memory_order_release);
        stopGeneration.fetch_add(1, std::memory_order_release);
        return "OK owner=legacy";
    }
    if (action == "os-arrangement-status") {
        // Read-only diagnostics: never switches playback ownership from the
        // existing sampler or accesses mutable arrangement objects.
        return "OK owner=" + std::string(typedArrangementEnabled.load(std::memory_order_acquire) ? "arrangement" : "legacy")
            + " sync=" + std::string(typedArrangementSyncOk.load(std::memory_order_acquire) ? "valid" : "invalid")
            + " successful_syncs=" + std::to_string(typedArrangementSyncRevision.load(std::memory_order_acquire))
            + " published=" + std::to_string(arrangementBridge.snapshots.revision())
            + " applied=" + std::to_string(arrangementBridge.snapshots.acknowledgedRevision());
    }
    if (action == "os-audio-perf") {
        const uint64_t budgetUs = uint64_t(audio_frames) * 1000000ULL / uint64_t(audio_rate);
        return "OK callbacks=" + std::to_string(callbackCount.load(std::memory_order_relaxed))
            + " peak_us=" + std::to_string(callbackPeakUs.load(std::memory_order_relaxed))
            + " budget_us=" + std::to_string(budgetUs)
            + " over_budget=" + std::to_string(callbackOverBudget.load(std::memory_order_relaxed))
            + " voice_limit=" + std::to_string(maxActiveVoices)
            + " peak_voices=" + std::to_string(peakPolyphony.load(std::memory_order_relaxed))
            + " voice_steals=" + std::to_string(voiceLimitSteals.load(std::memory_order_relaxed));
    }
    if (action == "os-mix-probe") {
        if (argument == "on" || argument == "off")
            mixProbeEnabled.store(argument == "on", std::memory_order_relaxed);
        else if (!argument.empty())
            return "ERR usage: os-mix-probe [on|off]";
        return "OK enabled=" + std::to_string(mixProbeEnabled.load(std::memory_order_relaxed))
            + " frames=" + std::to_string(mixProbeFrames.load(std::memory_order_relaxed))
            + " clamped=" + std::to_string(mixProbeClampedFrames.load(std::memory_order_relaxed))
            + " master_in_peak=" + std::to_string(mixProbeMasterInputPeak.load(std::memory_order_relaxed))
            + " pre_clamp_peak=" + std::to_string(mixProbeOutputPeak.load(std::memory_order_relaxed));
    }
    if (action == "os-mix-profile") {
        const auto count = mixProfileSamples.load(std::memory_order_relaxed);
        std::string result = "OK samples=" + std::to_string(count);
        const char* stages[] = {"voices_and_instrument_fx", "track_and_submix_fx", "master_fx"};
        for (size_t i = 0; i < mixProfileTotalNs.size(); ++i) {
            result += " " + std::string(stages[i]) + "_avg_ns="
                + std::to_string(mixProfileTotalNs[i].load(std::memory_order_relaxed) / std::max(1u, count))
                + " " + stages[i] + "_peak_ns=" + std::to_string(mixProfilePeakNs[i].load(std::memory_order_relaxed));
        }
        return result;
    }
    if (action == "os-audio-stages") {
        // Control thread only: format read-only snapshots of lock-free counters.
        // stage peak values are independent maxima, not additive per-callback timings.
        std::string result = "OK";
        constexpr const char* pathNames[2] = {"legacy", "typed"};
        constexpr const char* stageNames[3] = {"setup", "dsp", "post"};
        for (unsigned path = 0; path < 2; ++path) {
            const auto count = pathCallbackCount[path].load(std::memory_order_relaxed);
            result += " " + std::string(pathNames[path]) + "_callbacks=" + std::to_string(count);
            for (unsigned stage = 0; stage < 3; ++stage) {
                const std::string name = std::string(pathNames[path]) + "_" + stageNames[stage];
                result += " " + name + "_peak_us=" + std::to_string(stagePeakUs[path][stage].load(std::memory_order_relaxed));
                result += " " + name + "_total_us=" + std::to_string(stageTotalUs[path][stage].load(std::memory_order_relaxed));
            }
        }
        return result;
    }
    if (action == "os-export-status") {
        if (mixExportRequested.load() || mixExportActive.load()) return "OK exporting";
        const auto result = std::atomic_load(&mixExportResult);
        return result ? result->toStdString() : "OK idle";
    }
    if (action == "os-export") {
        if (!argument.empty() && argument != "tracks") return "ERR os-export [tracks]";
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        if (page.load() != 7 || mixExportRequested.load() || mixExportActive.load())
            return "ERR open the Arranger and stop any export";
        alignedExport.store(argument == "tracks", std::memory_order_relaxed);
        mixExportCancel.store(false, std::memory_order_release);
        mixExportRequested.store(true, std::memory_order_release);
        return "OK export queued";
    }
    if (action == "os-usb-host-status" || action == "os-usb-mouse-host-status") {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        std::string result = "OK " + std::string(usbHost.status());
        for (const auto& device : usbHost.devices())
            result += "\n" + device.address + "  " + device.type + "  " + device.name;
        return result;
    }
    if (action == "os-mouse-status") {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        return usbMouseConnected ? "OK connected " + std::to_string(mouseX) + " " + std::to_string(mouseY)
                                 : "OK disconnected";
    }
    if (action == "os-status") return "OK bpm=" + tempoText(bpm.load()).toStdString() + " bank=" + std::string(1, char('A' + activeBank.load())) + " pattern=" + std::to_string(activePattern.load()+1) + " files=" + std::to_string(files->size()) + " capture=" + std::to_string(captureState.load() == 1) + " song=" + std::to_string(songMode.load());
    if (action == "os-rescan") { scanBrowser(); return "OK files=" + std::to_string(std::atomic_load(&browserFiles)->size()); }
    if (action == "os-pitch") {
        std::istringstream args(argument); int pad = 0, semitones = 0; std::string extra;
        if (!(args >> pad >> semitones) || (args >> extra) || pad < 1 || pad > 16 || semitones < -24 || semitones > 24)
            return "ERR pitch: pad semitones(-24..24)";
        slots[size_t(activeBank.load()*16 + pad-1)].pitch.store(semitones);
        typedDrumParametersDirty.store(true, std::memory_order_release); return "OK pitch";
    }
    if (action == "os-reverse" || action == "os-loop") {
        std::istringstream args(argument); int pad = 0; std::string state, extra;
        if (!(args >> pad >> state) || (args >> extra) || pad < 1 || pad > 16 || (state != "on" && state != "off"))
            return "ERR usage: pad(1..16) on|off";
        auto& slot = slots[size_t(activeBank.load()*16 + pad - 1)];
        (action == "os-reverse" ? slot.reverse : slot.loop).store(state == "on");
        typedDrumParametersDirty.store(true, std::memory_order_release);
        return "OK " + action;
    }
    if (action == "os-browser-open") return browserEnter() ? "OK opened" : "ERR not a directory";
    if (action == "os-browser-back") return browserBack() ? "OK back" : "ERR at sources";
    if (action == "os-browser-home") { browserDirectory = juce::File(); browserRoot = juce::File(); scanBrowser(); return "OK sources"; }
    if (action == "os-browse") {
        try { const int index = std::stoi(argument); if (index < 1 || size_t(index) > files->size()) return "ERR file range"; browserIndex.store(index-1); return "OK " + (*files)[size_t(index-1)].getFileName().toStdString(); }
        catch (...) { return "ERR file index"; }
    }
    if (action == "os-assign") {
        try { const int pad = std::stoi(argument); if (pad < 1 || pad > 16 || !browserSelectedAudio()) return "ERR pad/file"; return assignFile(unsigned(activeBank.load()*16 + pad-1), (*files)[std::min(size_t(std::max(0, browserIndex.load())), files->size()-1)]) ? "OK assigned" : "ERR load audio"; }
        catch (...) { return "ERR pad"; }
    }
    if (action == "os-chop") {
        try { const int pad = std::stoi(argument); return pad >= 1 && pad <= 16 && chopSample(unsigned(activeBank.load()*16 + pad-1)) ? "OK chopped" : "ERR chop"; }
        catch (...) { return "ERR chop"; }
    }
    if (action == "os-input-source") {
        if (argument.empty()) {
            return std::string("OK source=") + arrangerInputNames[size_t(arrangerInputSource.load())] +
                " route_failed=" + (arrangerInputRouteFailed.load() ? "1" : "0") +
                " usb=" + arrangerUsbInput.json();
        }
        if (captureState.load(std::memory_order_acquire) != 0) return "ERR capture busy";
        for (const auto source : arrangerInputChoices) {
            if (argument == arrangerInputNames[size_t(source)]) {
                arrangerInputSourceRequest.store(int(source), std::memory_order_release);
                return "OK input source requested";
            }
        }
        return "ERR use os-input-source off|line|line-left|line-right|mic|usb|interface";
    }
    if (action == "os-capture") {
        if (argument == "start") { if (captureState.load() != 0) return "ERR capture busy"; capturedFrames.store(0); captureState.store(1, std::memory_order_release); return "OK capture started"; }
        if (argument == "stop") return requestCaptureStop() ? "OK saving pending" : "ERR not recording";
        return "ERR capture start|stop";
    }
    if (action == "os-song") { if (argument == "on") songMode.store(true); else if (argument == "off") songMode.store(false); else return "ERR song on|off"; return "OK song"; }
    if (action == "os-song-set") {
        std::istringstream args(argument); int bar=0, pat=0;
        if (!(args >> bar >> pat) || bar < 1 || bar > 16 || pat < 1 || pat > 128) return "ERR song-set bar pattern";
        song[size_t(bar-1)].store(uint8_t(pat-1)); songLength.store(std::max(songLength.load(), bar)); return "OK song-set";
    }
    if (action == "os-fx") {
        std::istringstream args(argument); std::string which; float value = -1;
        if (!(args >> which >> value) || !std::isfinite(value) || value < 0 || value > 1) return "ERR fx drive|cutoff 0..1";
        if (which == "drive") drive.store(value); else if (which == "cutoff") cutoff.store(value); else return "ERR fx name";
        return "OK fx";
    }
    if (action == "os-project-rescan") { scanProjects(); return "OK projects=" + std::to_string(std::atomic_load(&projectFiles)->size()); }
    if (action == "os-project-list") {
        scanProjects();
        std::string result = "OK";
        for (const auto& f : *std::atomic_load(&projectFiles)) result += "\n" + f.getFileName().toStdString();
        return result;
    }
    if (action == "os-project-select") {
        try {
            const int index = std::stoi(argument);
            const auto projects = std::atomic_load(&projectFiles);
            if (index < 1 || size_t(index) > projects->size()) return "ERR project index";
            projectIndex.store(index-1);
            return "OK selected " + (*projects)[size_t(index-1)].getFileName().toStdString();
        } catch (...) { return "ERR project index"; }
    }
    if (action == "os-project-name") {
        const juce::String name = juce::String::fromUTF8(argument.c_str()).trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf("/\\")) return "ERR project name";
        projectNameDraft = name;
        return "OK project name";
    }
    if (action == "os-project-collect")
        return saveProject(false, true) ? "OK " + collectedProjectFolder.getFullPathName().toStdString() : "ERR collect";
    if (action == "os-save") return saveProject() ? "OK saved" : "ERR save";
    if (action == "os-load") {
        if (!loadProject()) return "ERR load";
        page.store(7, std::memory_order_release);
        playlistMode.store(true, std::memory_order_release);
        return "OK loaded";
    }
    if (action == "os-play" && typedArrangementEnabled.load(std::memory_order_acquire)) {
        if (!typedArrangementSyncOk.load(std::memory_order_acquire)) return "ERR arrangement sync invalid";
        if (!opensampl_arrangement::queuePlayAtTempo(arrangementBridge, double(bpm.load(std::memory_order_acquire))))
            return "ERR arrangement command queue full or invalid tempo";
        return "OK arrangement playing";
    }
    if (action == "os-stop" && typedArrangementEnabled.load(std::memory_order_acquire)) {
        if (!arrangementBridge.submit({opensampl_arrangement::TransportCommandType::Stop}))
            return "ERR arrangement command queue full";
        silenceMixFxRequested.store(true, std::memory_order_release);
        return "OK arrangement stopped";
    }
    if (action == "os-play") { playing.store(false); currentStep.store(0); songPosition.store(0); midiAbsoluteTick.store(0); midiTick.store(0); playing.store(true); return "OK playing"; }
    if (action == "os-stop") { stopMonitorRequested.store(true, std::memory_order_relaxed); silenceMixFxRequested.store(true, std::memory_order_release); playing.store(false); recording.store(false); { std::lock_guard<std::mutex> lock(editMutex); midiEditor.endRecordingTake(); } currentStep.store(0); songPosition.store(0); midiAbsoluteTick.store(0); midiTick.store(0); stopGeneration.fetch_add(1, std::memory_order_release); return "OK stopped"; }
    if (action == "os-pattern") {
        try { const int number = std::stoi(argument); if (number < 1 || number > 128) return "ERR pattern range"; chooseSequence(number - 1); return "OK pattern"; }
        catch (...) { return "ERR pattern"; }
    }
    if (action == "os-step") {
        std::istringstream args(argument); int pad = 0, step = 0, velocity = 0;
        if (!(args >> pad >> step >> velocity) || pad < 1 || pad > 16 || step < 1 || step > 16 || velocity < 0 || velocity > 127) return "ERR step: pad step velocity";
        historySteps[size_t(activePattern.load())].reset();
        patterns[size_t(activePattern.load())][size_t(activeBank.load()*16 + pad - 1)][size_t(step - 1)].store(uint8_t(velocity));
        return "OK step";
    }
    if (action == "os-clear-pattern") {
        historySteps[size_t(activePattern.load())].reset();
        for (auto& lane : patterns[size_t(activePattern.load())]) for (auto& step : lane) step.store(0);
        return "OK cleared";
    }
    if (action == "os-bpm") {
        try {
            size_t parsed = 0;
            const double tempo = std::stod(argument, &parsed);
            if (parsed != argument.size() || !std::isfinite(tempo)) return "ERR bpm";
            if (tempo < 30.0 || tempo > 300.0) return "ERR bpm range";
            bpm.store(float(std::round(tempo * 100.0) / 100.0));
            return "OK bpm";
        } catch (...) { return "ERR bpm"; }
    }
    return {};
}
