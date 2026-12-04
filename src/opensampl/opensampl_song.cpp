// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

void OpenSamplApp::stopClassicSong() {
    playing.store(false);
    std::atomic_store(&classicSongPlayback, decltype(classicSongPlayback){});
    silenceMixFxRequested.store(true, std::memory_order_release);
    stopGeneration.fetch_add(1, std::memory_order_release);
    arrangerSeekTick.store(-1);
    midiAbsoluteTick.store(0);
    midiTick.store(0);
    currentStep.store(0);
}

std::vector<int> OpenSamplApp::classicSongChoices() const {
    std::vector<int> choices;
    for (size_t i = 0; i < sequenceCreated.size(); ++i)
        if (sequenceCreated[i].load() || int(i) == activePattern.load()) choices.push_back(int(i));
    return choices;
}

std::vector<opensampl_playlist::Clip> OpenSamplApp::classicSongClips() const {
    std::vector<opensampl_playlist::Clip> clips;
    clips.reserve(classicSong.size());
    int64_t position = 0;
    for (const auto& entry : classicSong) {
        const auto sequence = size_t(entry.sequence);
        const auto bars = sequenceBars[sequence].load();
        const auto start = std::clamp(entry.firstBar, 1, bars);
        const auto end = std::clamp(entry.lastBar, start, bars);
        const int64_t bar = sequenceBarTicks(entry.sequence);
        opensampl_playlist::Clip clip;
        clip.source = std::to_string(entry.sequence + 1);
        clip.position = position;
        clip.sourceOffset = (start - 1) * bar;
        clip.sourceLength = bars * bar;
        clip.loopLength = (end - start + 1) * bar;
        clip.length = clip.loopLength * entry.repeats;
        clip.loop = entry.repeats > 1;
        clips.push_back(std::move(clip));
        position += clips.back().length;
    }
    return clips;
}

bool OpenSamplApp::classicSongSurface(const SurfaceEvent& event) {
    if (!classicSongOpen.load()) return false;
    if (is_control(event.input, SurfaceControl::MainVolume) ||
        is_button(event.input, SurfaceButton::SixteenLevels)) return false;
    if (page.load() == 9) {
        if (is_button(event.input, SurfaceButton::SeqRecord)) return true;
        if (!is_button(event.input, SurfaceButton::Play) && !is_button(event.input, SurfaceButton::Stop))
            return false;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.pad == 11 && (event.midi.status & 0xf0) == 0x90 && event.midi.value && shiftHeld.load()) {
        stopClassicSong();
        classicSongOpen.store(false);
        playlistMode.store(true);
        return true;
    }
    if (event.syncing) return true;

    const auto button = [&](SurfaceButton b) { return event.input.pressed && is_button(event.input, b); };
    const int wheel = is_control(event.input, SurfaceControl::Wheel) ? event.input.delta : 0;
    classicSongRow = std::clamp(classicSongRow, 0, std::max(0, int(classicSong.size()) - 1));
    if (button(SurfaceButton::Stop)) {
        stopClassicSong();
        return true;
    }
    if (playing.load()) return true;
    if (classicSongView == SongView::Remove) {
        if (button(SurfaceButton::TopLeft)) classicSongView = SongView::List;
        if (button(SurfaceButton::TopMiddle) || button(SurfaceButton::WheelPush)) {
            if (!classicSong.empty()) classicSong.erase(classicSong.begin() + classicSongRow);
            classicSongRow = std::min(classicSongRow, std::max(0, int(classicSong.size()) - 1));
            classicSongStatus = "SONG ENTRY REMOVED";
            classicSongView = SongView::List;
        }
        return true;
    }
    if (classicSongView == SongView::Convert) {
        if (button(SurfaceButton::TopLeft)) classicSongView = SongView::List;
        if (button(SurfaceButton::TopMiddle) || button(SurfaceButton::TopRight)) {
            classicSongStatus = convertClassicSong(button(SurfaceButton::TopRight));
            classicSongView = SongView::List;
        }
        return true;
    }
    if (classicSongView == SongView::Picker) {
        const auto choices = classicSongChoices();
        classicSongChoice = std::clamp(classicSongChoice + wheel, 0, int(choices.size()) - 1);
        if (button(SurfaceButton::TopLeft)) classicSongView = SongView::List;
        if (button(SurfaceButton::TopMiddle) || button(SurfaceButton::WheelPush)) {
            const int sequence = choices[size_t(classicSongChoice)];
            classicSongRow = classicSong.empty() ? 0 : classicSongRow + 1;
            classicSong.insert(classicSong.begin() + classicSongRow,
                {sequence, 1, sequenceBars[size_t(sequence)].load(), 1});
            sequenceCreated[size_t(sequence)].store(true);
            classicSongStatus.clear();
            classicSongView = SongView::List;
        }
        return true;
    }
    if (button(SurfaceButton::Play) && !classicSong.empty()) {
        stopClassicSong();
        classicSongStatus.clear();
        std::atomic_store(&classicSongPlayback,
            std::make_shared<const std::vector<opensampl_playlist::Clip>>(classicSongClips()));
        playlistMode.store(false);
        playing.store(true, std::memory_order_release);
    } else if (button(SurfaceButton::TopLeft)) {
        if (classicSong.size() >= classicSongLimit) classicSongStatus = "SONG LIST IS FULL";
        else {
            const auto choices = classicSongChoices();
            classicSongChoice = int(std::find(choices.begin(), choices.end(), activePattern.load()) - choices.begin());
            classicSongView = SongView::Picker;
        }
    } else if (!classicSong.empty()) {
        if (button(SurfaceButton::TopRight)) classicSongView = SongView::Convert;
        else if (button(SurfaceButton::Erase) || button(SurfaceButton::TopMiddle))
            classicSongView = SongView::Remove;
        else if (button(SurfaceButton::WheelPush)) classicSongField = (classicSongField + 1) % 4;
        else if (wheel && !classicSongField) {
            classicSongRow = std::clamp(classicSongRow + wheel, 0, int(classicSong.size()) - 1);
        } else {
            auto& entry = classicSong[size_t(classicSongRow)];
            const int bars = sequenceBars[size_t(entry.sequence)].load();
            const int start = std::clamp(entry.firstBar, 1, bars);
            const int end = std::clamp(entry.lastBar, start, bars);
            const int value = event.input.value;
            const int field = is_control(event.input, SurfaceControl::K1) ? 1 :
                is_control(event.input, SurfaceControl::K2) ? 2 :
                is_control(event.input, SurfaceControl::K3) ? 3 : 0;
            if (wheel && classicSongField) {
                entry.firstBar = classicSongField == 1 ? std::clamp(start + wheel, 1, end) : start;
                entry.lastBar = classicSongField == 2 ? std::clamp(end + wheel, start, bars) : end;
                if (classicSongField == 3) entry.repeats = std::clamp(entry.repeats + wheel, 1, 64);
                classicSongStatus.clear();
            } else if (field) {
                entry.firstBar = field == 1 ? 1 + (value * (end - 1) + 63) / 127 : start;
                entry.lastBar = field == 2 ? start + (value * (bars - start) + 63) / 127 : end;
                if (field == 3) entry.repeats = 1 + (value * 63 + 63) / 127;
                classicSongStatus.clear();
            }
        }
    }
    return true;
}

void OpenSamplApp::drawClassicSong(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const auto label = [&](const juce::String& content, int x, int y, int w, int h,
                           float size, juce::Colour colour, juce::Justification alignment = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(content, x, y, w, h, alignment, 1);
    };
    label("Song Mode", 12, 3, 170, 27, 19, ink);
    label(playing.load() ? "PLAYING" : "SHIFT+SONG  ARRANGER", 170, 3, 140, 27, 10, accent, juce::Justification::centredRight);
    const int selectedRowForSong = std::clamp(classicSongRow, 0, std::max(0, int(classicSong.size()) - 1));
    if (classicSongView == SongView::Remove) {
        card(g, {12.f, 49.f, 296.f, 139.f});
        label("Remove song entry?", 24, 67, 272, 25, 18, ink);
        if (!classicSong.empty())
            label("Row " + juce::String(selectedRowForSong + 1) + "  /  Sequence " +
                      juce::String(classicSong[size_t(selectedRowForSong)].sequence + 1),
                  24, 105, 272, 23, 14, accent);
        label("The source sequence stays in the project.", 24, 140, 272, 22, 11, muted);
        label("B1 CANCEL     B2 / PUSH REMOVE", 12, 206, 296, 25, 12, ink);
        return;
    }
    if (classicSongView != SongView::List) {
        card(g, {12.f, 49.f, 296.f, 139.f});
        const bool picking = classicSongView == SongView::Picker;
        const auto choices = classicSongChoices();
        label(picking ? "Add sequence" : "Convert song to", 24, 67, 272, 25, 18, ink);
        label(picking ? "Sequence " + juce::String(choices[size_t(std::clamp(classicSongChoice, 0, int(choices.size()) - 1))] + 1)
                      : "Keep the song list and source sequences",
              24, 105, 272, 23, 14, accent);
        label(picking ? "Turn wheel to choose" : "Append clips to the existing Arranger",
              24, 140, 272, 22, 11, muted);
        label(picking ? "B1 BACK     B2 / PUSH ADD" : "B1 BACK     B2 SEQUENCE     B3 ARRANGER",
              12, 206, 296, 25, 12, ink);
        return;
    }
    label("Sequence", 17, 38, 120, 20, 12, muted);
    label("K1 Start", 137, 38, 58, 20, 12, classicSongField == 1 ? accent : muted);
    label("K2 End", 197, 38, 55, 20, 12, classicSongField == 2 ? accent : muted);
    label("K3 Reps", 255, 38, 55, 20, 12, classicSongField == 3 ? accent : muted);
    const auto clips = std::atomic_load(&classicSongPlayback);
    const auto tick = midiAbsoluteTick.load();
    int playingRow = -1;
    if (playing.load() && clips)
        for (size_t i = 0; i < clips->size(); ++i)
            if (tick >= (*clips)[i].position && tick < (*clips)[i].position + (*clips)[i].length)
                playingRow = int(i);
    const int selectedRow = playingRow >= 0 ? playingRow : std::min(classicSongRow, int(classicSong.size()) - 1);
    const int first = std::clamp(selectedRow - 2, 0, std::max(0, int(classicSong.size()) - 6));
    for (int i = first; i < std::min(first + 6, int(classicSong.size())); ++i) {
        const auto& entry = classicSong[size_t(i)];
        const int bars = sequenceBars[size_t(entry.sequence)].load();
        const int start = std::clamp(entry.firstBar, 1, bars);
        const int end = std::clamp(entry.lastBar, start, bars);
        const int y = 60 + (i - first) * 21;
        g.setColour(i == selectedRow ? selected : opensampl_popup::surface);
        g.fillRoundedRectangle(10.f, float(y), 300.f, 19.f, 3.f);
        label(juce::String(i + 1) + ".   Sequence " + juce::String(entry.sequence + 1), 17, y, 117, 19, 12, ink);
        label(juce::String(start), 137, y, 58, 19, 12, ink);
        label(juce::String(end), 197, y, 55, 19, 12, ink);
        label(juce::String(entry.repeats), 255, y, 55, 19, 12, ink);
    }
    if (classicSong.empty()) label("Press B1 to add a sequence.", 17, 71, 285, 23, 13, muted);
    label(classicSongStatus.isEmpty() ? "WHEEL SELECT   PUSH FIELD   PLAY / STOP" : classicSongStatus,
          12, 186, 296, 21, 10, accent);
    label("B1 ADD      ERASE / B2 REMOVE      B3 CONVERT", 12, 211, 296, 22, 12, ink);
}
