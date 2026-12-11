// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

namespace {
void drawKeypadLine(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::Font& font,
                    const juce::String& value, const juce::String& hint, juce::Colour colour,
                    std::optional<float> caret) {
    const float baseline = float(bounds.getY()) + .5f * (float(bounds.getHeight()) + font.getAscent() - font.getDescent());
    const float textWidth = juce::GlyphArrangement::getStringWidth(font, value);
    const float scroll = caret ? std::clamp(*caret - float(bounds.getWidth() - 12),
        0.f, std::max(0.f, textWidth - float(bounds.getWidth() - 2))) : 0.f;
    const float x = float(bounds.getX()) - scroll;
    juce::Graphics::ScopedSaveState clipped(g);
    g.reduceClipRegion(bounds);
    g.setColour(value.isEmpty() ? opensampl_popup::muted : colour);
    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText(font, value.isEmpty() ? hint : value,
                         x + (value.isEmpty() && !hint.isEmpty() && caret ? 5.f : 0.f), baseline);
    glyphs.draw(g);
    if (caret) {
        g.setColour(opensampl_popup::accent);
        g.fillRect(x + *caret, baseline - font.getAscent(), 1.f, font.getHeight());
    }
}
}

void OpenSamplApp::drawKeypadInput(juce::Graphics& g, const opensampl_lyrics::Editor& editor,
                                   const juce::String& hint, juce::Rectangle<int> bounds,
                                   float fontSize, juce::Colour colour) {
    const juce::Font font(opensampl_display::type(fontSize));
    const auto value = juce::String::fromUTF8(editor.text.c_str());
    const auto prefix = juce::String::fromUTF8(editor.text.data(), int(editor.cursor));
    drawKeypadLine(g, bounds, font, value, hint, colour, juce::GlyphArrangement::getStringWidth(font, prefix));
}

void OpenSamplApp::lightPhoneKeypad(SurfaceLights& lights) {
    for (unsigned pad = 0; pad < 16; ++pad)
        lights.pad(pad, opensampl_lyrics::Editor::isKeyPad(int(pad)) ? Rgb{0, 0, 110} : Rgb{0, 110, 0});
}

bool OpenSamplApp::lyricsSurface(const SurfaceEvent& event) {
    const auto kind = event.midi.status & 0xf0;
    const bool padDown = kind == 0x90 && event.midi.value > 0;
    const bool padUp = kind == 0x80 || (kind == 0x90 && !event.midi.value);
    if (event.pad >= 0 && event.pad < 16 && padUp && lyricsConsumedPads[size_t(event.pad)]) {
        lyricsConsumedPads[size_t(event.pad)] = false;
        return true;
    }
    constexpr int shortcutPad = 8;
    if (page.load() == 7 && event.pad == shortcutPad && padDown && shiftHeld.load() &&
        !flexerOpen.load() && !automationEditorOpen && !playlistTrackTypeEditing.load() &&
        !arrangerRecordWarning.load() && !sequenceSelector.load()) {
        lyricsConsumedPads[shortcutPad] = true;
        lyricsOpen = !lyricsOpen;
        lyricsVocalReady = false;
        lyricsEditor.commit();
        return true;
    }
    if (!lyricsOpen) return false;

    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_button(event.input, SurfaceButton::SampleRecord) || is_button(event.input, SurfaceButton::SeqRecord) ||
        is_button(event.input, SurfaceButton::Play) || is_button(event.input, SurfaceButton::Stop) ||
        is_control(event.input, SurfaceControl::MainVolume))
        return false;
    if (event.pad >= 0 && event.pad < 16) {
        if (padUp) return false;
        if (padDown) {
            lyricsConsumedPads[size_t(event.pad)] = true;
            if (!lyricsReadMode) {
                if (event.pad != 15) lyricsEditor.tapPad(event.pad, Clock::now());
                else if (shiftHeld.load()) lyricsEditor.paste();
                else lyricsEditor.copy();
            }
        }
        return true;
    }
    if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing) {
        const int delta = event.input.delta;
        if (!lyricsReadMode) {
            lyricsEditor.move(delta, shiftHeld.load());
        } else if (shiftHeld.load()) {
            lyricsScroll = std::clamp(lyricsScroll + delta, 0, int(lyricsEditor.text.size()));
        } else if (delta && captureState.load() == 0 && !recording.load()) {
            const bool running = playing.load();
            const int64_t queued = arrangerSeekTick.load();
            const int bar = running ? int((queued >= 0 ? queued : midiAbsoluteTick.load()) / projectBarTicks()) :
                                       playlistCursorBar.load();
            const int nextBar = std::clamp(bar + delta, 0, 255);
            playlistCursorBar.store(nextBar);
            playlistFineOffset.store(0);
            if (running) arrangerSeekTick.store(int64_t(nextBar) * projectBarTicks(), std::memory_order_release);
        }
        return true;
    }
    if (event.input.kind == SurfaceInput::Kind::Button && !event.input.pressed) return false;
    if (event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) {
            lyricsEditor.commit();
            lyricsVocalReady = false;
            lyricsOpen = false;
        } else if (is_button(event.input, SurfaceButton::TopMiddle)) {
            lyricsEditor.commit();
            lyricsReadMode = !lyricsReadMode;
        } else if (!lyricsReadMode && is_button(event.input, SurfaceButton::Erase)) {
            lyricsEditor.erase();
        } else if (!lyricsReadMode && is_button(event.input, SurfaceButton::WheelPush)) {
            lyricsEditor.commit();
        }
    }
    return true;
}

void OpenSamplApp::drawLyrics(juce::Graphics& g) {
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, panel = opensampl_popup::surface;
    const auto label = [&](const juce::String& text, int x, int y, int w, int h, float size, juce::Colour colour,
                           juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(text, x, y, w, h, align, 1);
    };
    opensampl_popup::screen(g);
    label("Lyrics", 12, 3, 92, 24, 20, ink);
    const int capture = captureState.load();
    const bool running = playing.load();
    const int64_t queued = arrangerSeekTick.load();
    const int64_t tick = std::max<int64_t>(0, capture == 1 && !arrangerVocalPositioned.load() ?
        arrangerCaptureTick.load() : running ? (queued >= 0 ? queued : midiAbsoluteTick.load()) :
        int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load());
    label("BAR " + juce::String(tick / projectBarTicks() + 1) + "." + juce::String((tick % projectBarTicks()) / (4096 / meters[size_t(projectMeter.load())].unit) + 1),
          111, 3, 92, 24, 13, ink, juce::Justification::centred);
    if (capture == 1 && arrangerCapture.load())
        label("REC", 215, 3, 93, 24, 13, juce::Colour(0xffff6e6e), juce::Justification::centredRight);
    else if (capture > 1)
        label("SAVING TAKE", 215, 3, 93, 24, 11, muted, juce::Justification::centredRight);
    else if (running)
        label("PLAY", 215, 3, 93, 24, 13, accent, juce::Justification::centredRight);
    else if (lyricsVocalReady)
        label(notice.load() == 2 ? "TAKE FAILED" : "REC READY", 215, 3, 93, 24, 11,
              notice.load() == 2 ? juce::Colour(0xffff6e6e) : accent, juce::Justification::centredRight);

    int64_t end = projectBarTicks();
    const auto clips = publishedPlaylist();
    for (const auto& clip : *clips) end = std::max(end, clip.position + clip.length);
    if (arrangerLoopEnabled.load() && capture == 0) end = int64_t(arrangerLoopBars.load()) * projectBarTicks();
    end = std::max(end, (tick / projectBarTicks() + 1) * projectBarTicks());
    const int progress = int(tick * 294 / end);
    g.setColour(panel);
    g.fillRoundedRectangle(12.f, 30.f, 296.f, 5.f, 2.f);
    g.setColour(accent.withAlpha(0.45f));
    if (progress > 0) g.fillRect(13, 31, progress, 3);
    g.setColour(capture == 1 ? juce::Colour(0xffff6e6e) : accent);
    g.fillRect(12 + progress, 28, 2, 9);

    label("B1 BACK", 12, 41, 60, 15, 10, muted);
    label(lyricsReadMode ? "B2 EDIT" : "B2 READ", 84, 41, 57, 15, 10, accent);
    label(capture == 1 ? "STOP / SAMPLE REC TO END" :
          lyricsReadMode ? "WHEEL CUE / S+WHEEL SCROLL" : "WHEEL TEXT / S+WHEEL SELECT",
          145, 41, 163, 15, 9, muted, juce::Justification::centredRight);

    constexpr int columns = 37;
    auto lineStarts = std::vector<size_t>{0};
    const auto& value = lyricsEditor.text;
    int column = 0;
    for (size_t i = 0; i < value.size(); ++i) {
        if ((static_cast<unsigned char>(value[i]) & 0xc0) == 0x80) continue;
        if (column == columns && value[i] != '\n') {
            lineStarts.push_back(i);
            column = 0;
        }
        if (value[i] == '\n') {
            lineStarts.push_back(i + 1);
            column = 0;
        } else ++column;
    }
    const int lines = int(lineStarts.size());
    const int cursorLine = int(std::upper_bound(lineStarts.begin(), lineStarts.end(), lyricsEditor.cursor) -
        lineStarts.begin()) - 1;
    const int visible = lyricsReadMode ? 10 : 5;
    const int lastFirst = std::max(0, lines - visible);
    if (!lyricsReadMode) {
        lyricsScroll = std::clamp(lyricsScroll, std::max(0, cursorLine - visible + 1), cursorLine);
    }
    lyricsScroll = std::clamp(lyricsScroll, 0, lastFirst);
    g.setColour(panel);
    g.fillRoundedRectangle(10.f, 60.f, 300.f, float(visible * 16 + 7), 4.f);
    const juce::Font mono(opensampl_display::type(juce::Font::getDefaultMonospacedFontName(), 12.f, juce::Font::plain));
    if (value.empty() && lyricsReadMode)
        label("No lyrics yet. B2 to edit", 17, 65, 282, 18, 12, muted);

    const auto [selectionStart, selectionEnd] = lyricsEditor.selection();
    for (int row = 0; row < visible && lyricsScroll + row < lines; ++row) {
        const int line = lyricsScroll + row;
        const size_t start = lineStarts[size_t(line)];
        const size_t end = line + 1 < lines ? lineStarts[size_t(line + 1)] : value.size();
        const size_t length = end - start - (end > start && value[end - 1] == '\n' ? 1 : 0);
        const int y = 64 + row * 16;
        const auto xAt = [&](size_t position) {
            const auto prefix = juce::String::fromUTF8(value.data() + start,
                int(std::min(position, start + length) - start));
            return 16.f + juce::GlyphArrangement::getStringWidth(mono, prefix);
        };
        const size_t firstSelected = std::max(selectionStart, start);
        const size_t lastSelected = std::min(selectionEnd, end);
        if (!lyricsReadMode && firstSelected < lastSelected) {
            const float left = xAt(firstSelected);
            const float right = xAt(lastSelected) + (lastSelected > start + length ? 5.f : 0.f);
            g.setColour(opensampl_popup::selected.brighter(.35f));
            g.fillRoundedRectangle(left, float(y), right - left, 16.f, 2.f);
        }
        const auto lineText = juce::String::fromUTF8(value.data() + start, int(length));
        if (!lyricsReadMode && line == cursorLine)
            drawKeypadLine(g, {16, y, 286, 16}, mono, lineText, {}, ink, xAt(lyricsEditor.cursor) - 16.f);
        else
            drawKeypadLine(g, {16, y, 286, 16}, mono, lineText, {}, ink, std::nullopt);
    }
    if (!lyricsReadMode) {
        drawPhoneKeypad(g, 154, true);
    } else if (lines > visible) {
        label(juce::String(lyricsScroll + 1) + " / " + juce::String(lines),
              220, 227, 88, 12, 9, muted, juce::Justification::centredRight);
    }
}

void OpenSamplApp::drawPhoneKeypad(juce::Graphics& g, int top, bool multiline) {
    static constexpr std::array<const char*,16> padLabels {{
        "7 PQRS", "8 TUV", "9 WXYZ", "SPACE",
        "4 GHI", "5 JKL", "6 MNO", "NEW LINE",
        "1 PUNCT", "2 ABC", "3 DEF", "DELETE",
        "CURSOR <", "CURSOR >", "CASE", "0"
    }};
    for (size_t pad = 0; pad < padLabels.size(); ++pad) {
        const int x = 12 + int(pad % 4) * 75;
        const int y = top + (3 - int(pad / 4)) * 20;
        const bool keypad = opensampl_lyrics::Editor::isKeyPad(int(pad));
        g.setColour(keypad ? juce::Colour(0xff203b63) : juce::Colour(0xff234735));
        g.fillRoundedRectangle(float(x), float(y), 71.f, 17.f, 3.f);
        g.setColour(keypad ? juce::Colour(0xffa8caff) : juce::Colour(0xffa0edbf));
        g.setFont(juce::Font(opensampl_display::type(9.f)));
        const char* label = padLabels[pad];
        if (pad == 7 && !multiline) label = "UNDERSCORE";
        if (pad == 15 && multiline) label = shiftHeld.load() ? "PASTE" : "COPY";
        g.drawFittedText(label, x + 2, y, 67, 17, juce::Justification::centred, 1);
    }
}

void OpenSamplApp::beginProjectNameEditing(const juce::String& initial) {
    projectNameEditor.reset(initial.toStdString());
    projectNameDraft = initial;
    projectNaming.store(true);
}

bool OpenSamplApp::projectNamePadSurface(const SurfaceEvent& event) {
    if (event.pad < 0 || event.pad >= 16) return false;
    const auto kind = event.midi.status & 0xf0;
    if ((kind == 0x80 || (kind == 0x90 && !event.midi.value)) &&
        projectNameConsumedPads[size_t(event.pad)]) {
        projectNameConsumedPads[size_t(event.pad)] = false;
        return true;
    }
    if (page.load() != 4 || !projectNaming.load()) return false;
    if (kind == 0x90 && event.midi.value) {
        projectNameConsumedPads[size_t(event.pad)] = true;
        if (!projectNameClearConfirm.load() && !projectNamePresetsOpen.load())
            projectNameEditor.tapPad(event.pad, Clock::now(), false);
    }
    return true;
}

void OpenSamplApp::drawProjectNameEditor(juce::Graphics& g) {
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent;
    const auto text = [&](const char* value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawText(value, x, y, w, h, juce::Justification::centredLeft, true);
    };
    opensampl_popup::screen(g);
    text("Name Project", 12, 6, 296, 25, 20, ink);
    text("B1 BACK", 12, 34, 95, 16, 10, muted);
    const bool named = juce::String::fromUTF8(projectNameEditor.text.c_str()).trim().isNotEmpty();
    text(named ? "B3 SAVE" : "ENTER A NAME", 111, 34, 101, 16, 10, accent);
    text("SHIFT+B3 PRESETS", 202, 34, 106, 16, 9, muted);
    g.setColour(opensampl_popup::surface);
    g.fillRoundedRectangle(12.f, 58.f, 296.f, 44.f, 5.f);
    drawKeypadInput(g, projectNameEditor, "Enter project name", {18, 61, 280, 33}, 15.f, ink);
    text("WHEEL TO MOVE CURSOR", 12, 113, 174, 15, 9, muted);
    text("SHIFT+B2 CLEAR", 217, 113, 91, 15, 9, muted);
    drawPhoneKeypad(g, 143, false);
}
