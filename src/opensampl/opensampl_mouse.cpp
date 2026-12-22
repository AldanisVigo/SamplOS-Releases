// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/remote_protocol.h"

namespace {
constexpr int timelineLeft = 43;
constexpr int timelineRight = 307;
constexpr int trackTop = 106;
constexpr int screenWidth = 320;
constexpr int screenHeight = 240;

int pixelForTick(int64_t tick, int64_t firstTick, int barWidth, int64_t barTicks) {
    const auto distance = std::clamp(tick - firstTick, -barTicks, 256 * barTicks);
    return timelineLeft + int(distance * barWidth / barTicks);
}
}

bool OpenSamplApp::canMouseEditArranger() const {
    return page.load() == 7 && !studioMode.load() && displayLayout.load() == DisplayLayout::Page &&
        canDeleteArrangerTrack() && !shutdownInProgress && !recoveryPrompt.load() &&
        deviceDialog == DeviceDialog::None && !sdDiskPaused.load() && !sectionEditorOpen &&
        !pendingArrangerPlacement && !automationEditorOpen && !arrangerMultiCopyOpen && !arrangerAutomationCopy &&
        !arrangerCutTool && !playlistTrackTypeEditing.load() && !arrangerLoopEditing.load() &&
        !playlistLoopEditing.load() && !playlistMoving.load() && !knobFxOpen.load() && !flexerOpen.load() &&
        !classicSongOpen.load() && !projectOperationVisible.load() && !exportOptionsOpen.load();
}

bool OpenSamplApp::beginArrangerMouse(int x, int y, int firstBar, int barWidth,
                                     int firstTrack, int rows, int rowHeight) {
    if (!canMouseEditArranger() || x < timelineLeft || x >= timelineRight ||
        y < trackTop || y >= trackTop + rows * rowHeight) return false;
    const int row = (y - trackTop) / rowHeight;
    const auto trackRows = arrangerTimelineRows();
    if (firstTrack + row >= int(trackRows.size())) return false;
    const int track = trackRows[size_t(firstTrack + row)];
    if (track >= arrangerTrackCount) return false;

    // Automation occupies the bottom of the row. Leave its child lanes to
    // the existing Arranger controls, even when their bars overlap a clip.
    std::array<std::pair<int, int>, 2> keys {};
    int lanes = 0;
    const int maxLanes = rowHeight >= 32 ? 2 : 1;
    for (const auto& region : insertAutomationClips) {
        if (region.channel != track) continue;
        const auto key = std::make_pair(int(region.slot), int(region.parameter));
        if (std::find(keys.begin(), keys.begin() + lanes, key) != keys.begin() + lanes) continue;
        keys[size_t(lanes++)] = key;
        if (lanes == maxLanes) break;
    }
    const int childHeight = lanes ? std::clamp((rowHeight - 10) / (lanes + 1), 7, 12) : 0;
    const int clipHeight = std::max(7, rowHeight - 2 - lanes * childHeight);
    if ((y - trackTop) % rowHeight >= clipHeight) return false;

    const auto barTicks = projectBarTicks();
    const auto firstTick = firstBar * int64_t(barTicks);
    const auto& clips = playlist.clips();
    const auto found = std::find_if(clips.rbegin(), clips.rend(), [&](const auto& clip) {
        if (clip.track != track || clip.length > INT64_MAX - clip.position) return false;
        const auto left = pixelForTick(clip.position, firstTick, barWidth, barTicks);
        const auto right = pixelForTick(clip.position + clip.length, firstTick, barWidth, barTicks);
        return x >= left && x < right;
    });
    selectedInsertAutomationClip = 0;
    selectedAutomationPointTick = -1;
    flexerLaneSelected = knobFxLaneSelected = arrangerAudioSelection = false;
    if (found == clips.rend()) {
        selectArrangerClip(0);
        playlistTrack.store(track);
        playlistCursorBar.store(std::clamp(firstBar + (x - timelineLeft) / barWidth, 0, 255));
        playlistFineOffset.store(0);
        return true;
    }

    const int left = pixelForTick(found->position, firstTick, barWidth, barTicks);
    const int right = pixelForTick(found->position + found->length, firstTick, barWidth, barTicks);
    const int edge = std::min(4, (right - left) / 3);
    MouseDrag drag;
    drag.original = *found;
    drag.x = x;
    drag.y = y;
    drag.firstBar = firstBar;
    drag.barWidth = barWidth;
    drag.firstTrack = firstTrack;
    drag.trackRows = trackRows;
    drag.rows = rows;
    drag.rowHeight = rowHeight;
    if (left >= timelineLeft && x - left < edge)
        drag.action = MouseDrag::Action::TrimLeft;
    else if (right <= timelineRight && right - x <= edge)
        drag.action = MouseDrag::Action::TrimRight;
    mouseDrag = std::move(drag);
    selectArrangerClip(found->id);
    return true;
}

void OpenSamplApp::updateArrangerMouse() {
    if (!mouseDrag) return;
    auto& drag = *mouseDrag;
    drag.preview.reset();
    const auto* clip = playlist.find(drag.original.id);
    if (!canMouseEditArranger() || !clip || clip->position != drag.original.position ||
        clip->length != drag.original.length || clip->track != drag.original.track ||
        clip->source != drag.original.source) {
        mouseDrag.reset();
        return;
    }

    const int y = displayContentY(mouseY) + opensampl_remote::arrangerTimelineLift;
    const int dx = mouseX - drag.x;
    if (!drag.moved && std::abs(dx) < 2 && std::abs(y - drag.y) < 3) return;
    drag.moved = true;
    if (mouseX < timelineLeft || mouseX >= timelineRight) return;

    const int64_t barTicks = projectBarTicks();
    constexpr int64_t grid = opensampl_playlist::ticksPerBeat / 4;
    const auto delta = int64_t(std::llround(double(dx) * double(barTicks) /
                                           (double(drag.barWidth) * grid))) * grid;
    opensampl_playlist::Playlist scratch;
    const auto id = scratch.add(drag.original);
    if (!id) return;
    switch (drag.action) {
    case MouseDrag::Action::Move: {
        if (y < trackTop || y >= trackTop + drag.rows * drag.rowHeight) return;
        const int row = drag.firstTrack + (y - trackTop) / drag.rowHeight;
        if (row < 0 || row >= int(drag.trackRows.size())) return;
        const int track = drag.trackRows[size_t(row)];
        if (track >= arrangerTrackCount) return;
        const int type = arrangerTrackType(track);
        if (clip->kind == opensampl_playlist::Kind::Pattern ? !allowsPattern(type) : !allowsAudio(type)) return;
        if (delta > INT64_MAX - clip->position ||
            !scratch.move(id, std::max<int64_t>(0, clip->position + delta), track)) return;
        break;
    }
    case MouseDrag::Action::TrimLeft:
        if (!scratch.trimLeft(id, delta)) return;
        break;
    case MouseDrag::Action::TrimRight:
        if (delta > INT64_MAX - clip->length || clip->length + delta <= 0 ||
            !scratch.resizeRight(id, clip->length + delta)) return;
        break;
    }
    auto candidate = *scratch.find(id);
    if (candidate.position >= 256 * barTicks || candidate.length > 256 * barTicks - candidate.position) return;
    candidate.id = clip->id;
    drag.preview = std::move(candidate);
}

void OpenSamplApp::endArrangerMouse(bool commit) {
    if (!mouseDrag) return;
    if (commit) updateArrangerMouse();
    auto drag = std::exchange(mouseDrag, {});
    if (!commit || !drag) return;
    const auto* clip = playlist.find(drag->original.id);
    if (!clip) return;

    if (drag->preview) {
        const auto& proposed = *drag->preview;
        if (clip->position != proposed.position || clip->track != proposed.track || clip->length != proposed.length) {
            EditHistoryScope history(*this);
            if (playlist.update(clip->id, proposed)) publishPlaylist();
        }
    }
    playlistTrack.store(clip->track);
    playlistCursorBar.store(int(std::min<int64_t>(255, clip->position / projectBarTicks())));
    playlistFineOffset.store(int(clip->position % projectBarTicks()));
}

void OpenSamplApp::applyUsbMouseEvents(const UsbMouse::Poll& input) {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    const auto cancel = [&] {
        endArrangerMouse(false);
        if (mouseUsesRemote) remotePointerRelease();
        mouseUsesRemote = usbMouseDown = false;
        mouseDeltaX = mouseDeltaY = mouseWheel = 0;
        mouseButtonEdgeCount = 0;
    };
    if (input.connected != usbMouseConnected) {
        usbMouseConnected = input.connected;
        displayInputChanged.store(true, std::memory_order_release);
        cancel();
    }
    if (!input.connected) return;
    for (size_t i = 0; i < input.count; ++i) {
        const auto& event = input.events[i];
        switch (event.kind) {
        case UsbMouse::Kind::Cancel: cancel(); break;
        case UsbMouse::Kind::MoveX:
            mouseDeltaX = std::clamp(mouseDeltaX + std::clamp(event.value, -screenWidth, screenWidth), -screenWidth, screenWidth);
            break;
        case UsbMouse::Kind::MoveY:
            mouseDeltaY = std::clamp(mouseDeltaY + std::clamp(event.value, -screenHeight, screenHeight), -screenHeight, screenHeight);
            break;
        case UsbMouse::Kind::Wheel: mouseWheel = std::clamp(mouseWheel + std::clamp(event.value, -8, 8), -8, 8); break;
        case UsbMouse::Kind::Left:
            if (mouseButtonEdgeCount == mouseButtonEdges.size()) cancel();
            mouseButtonEdges[mouseButtonEdgeCount++] = event.value != 0;
            break;
        case UsbMouse::Kind::Sync:
            if (mouseDeltaX || mouseDeltaY || mouseWheel || mouseButtonEdgeCount)
                displayInputChanged.store(true, std::memory_order_release);
            mouseX = std::clamp(mouseX + std::exchange(mouseDeltaX, 0), 0, screenWidth - 1);
            mouseY = std::clamp(mouseY + std::exchange(mouseDeltaY, 0), 0, screenHeight - 1);
            if (usbMouseDown) {
                if (mouseDrag) updateArrangerMouse();
                else if (mouseUsesRemote) remotePointerMove(mouseX, mouseY, 0);
            }
            for (size_t edge = 0; edge < mouseButtonEdgeCount; ++edge) {
                const bool down = mouseButtonEdges[edge];
                if (down == usbMouseDown) continue;
                usbMouseDown = down;
                if (down) {
                    remotePointerPress(mouseX, mouseY, 0, true);
                    mouseUsesRemote = !mouseDrag &&
                        (remotePointerPad >= 0 || remotePointerButton >= 0 || remoteFaderBottom);
                } else {
                    endArrangerMouse(true);
                    if (mouseUsesRemote) remotePointerRelease();
                    mouseUsesRemote = false;
                }
            }
            mouseButtonEdgeCount = 0;
            if (const int wheel = std::exchange(mouseWheel, 0); wheel && !usbMouseDown)
                remoteControl(SurfaceControl::Wheel, uint8_t((-wheel + 128) % 128), 0);
            break;
        }
    }
}

void OpenSamplApp::serviceUsbMouse() {
    const auto events = usbMouse.poll();
    if (events.count || events.connected != usbMouseConnected) applyUsbMouseEvents(events);
}

void OpenSamplApp::drawUsbMouse(juce::Graphics& g) {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    if (!usbMouseConnected) return;
    if (mouseDrag && mouseDrag->preview && canMouseEditArranger()) {
        const auto& drag = *mouseDrag;
        const auto& clip = *drag.preview;
        const auto barTicks = projectBarTicks();
        const auto firstTick = drag.firstBar * int64_t(barTicks);
        const int left = std::clamp(pixelForTick(clip.position, firstTick, drag.barWidth, barTicks),
                                    timelineLeft, timelineRight);
        const int right = std::clamp(pixelForTick(clip.position + clip.length, firstTick, drag.barWidth, barTicks),
                                     timelineLeft, timelineRight);
        const auto row = std::find(drag.trackRows.begin(), drag.trackRows.end(), clip.track);
        const float y = float(trackTop - opensampl_remote::arrangerTimelineLift +
                              (int(row - drag.trackRows.begin()) - drag.firstTrack) * drag.rowHeight);
        const auto screenY = [](float contentY) {
            using opensampl_remote::navigationBottom;
            return navigationBottom + (contentY - 29.f) * (240.f - navigationBottom) / 211.f;
        };
        if (right > left) {
            g.setColour(juce::Colours::white.withAlpha(.85f));
            g.drawRect(float(left), screenY(y) + 1.f, float(right - left),
                       screenY(y + float(drag.rowHeight - 2)) - screenY(y) - 1.f, 1.f);
        }
    }

    juce::Path pointer;
    pointer.startNewSubPath(0.f, 0.f);
    pointer.lineTo(0.f, 12.f);
    pointer.lineTo(3.f, 9.f);
    pointer.lineTo(6.f, 14.f);
    pointer.lineTo(8.f, 13.f);
    pointer.lineTo(5.f, 8.f);
    pointer.lineTo(10.f, 8.f);
    pointer.closeSubPath();
    pointer.applyTransform(juce::AffineTransform::translation(float(mouseX), float(mouseY)));
    g.setColour(juce::Colours::black);
    g.strokePath(pointer, juce::PathStrokeType(2.5f));
    g.setColour(juce::Colours::white);
    g.fillPath(pointer);
}
