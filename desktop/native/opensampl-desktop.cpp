// SPDX-License-Identifier: AGPL-3.0-only
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "opensampl-desktop-engine.h"
#define OPENSAMPL_PREFLIGHT_LIBRARY
#include "opensampl-project-check.cpp"
#include <optional>
#include "opensampl-sequence-playback.h"
#include "opensampl-mpc-connection.h"
#include "opensampl/controller_transport.h"
#include "opensampl/arranger_interaction.h"
#include "opensampl-controller-sync.h"
#include "opensampl-studio-views.h"
#include "opensampl-standalone-chrome.h"
#include "opensampl/shared_fx_catalog.h"

namespace {
const auto ink = juce::Colour(0xfff4e9ec);
const auto surface = juce::Colour(0xff111116);
const auto muted = juce::Colour(0xffa8a4b0);
const auto red = juce::Colour(0xffe62442);
const auto gold = juce::Colour(0xffffd66a);
constexpr uint32_t trackPalette[] = {
    0xff287e73, 0xff3182ce, 0xffa05bd4, 0xffd35b70,
    0xffd68b3d, 0xffb5a448, 0xff3e9c9a, 0xff5d73c7,
    0xffb765a5, 0xffad754a, 0xff5e9e60, 0xffa6a6b3};
constexpr int barTicks[] = {4096, 2048, 3072, 5120, 3072, 3584, 4608, 6144, 1536};

juce::Colour trackColour(const Project& project, int track) {
    return juce::Colour(trackPalette[std::clamp(project.trackColours[size_t(track)], 0, 11)]);
}

void gradient(juce::Graphics& g, juce::Rectangle<float> area,
              juce::Colour top, juce::Colour bottom, float radius = 0) {
    g.setGradientFill(juce::ColourGradient::vertical(top, area.getY(), bottom, area.getBottom()));
    g.fillRoundedRectangle(area, radius);
}

class Studio : public juce::Component, private juce::Timer, private juce::AudioIODeviceCallback, private juce::MenuBarModel, private juce::MidiInputCallback, private juce::ListBoxModel, private juce::ScrollBar::Listener {
    enum class View { Main, Arranger, Sequencer, PianoRoll, DrumGrid, Mixer, SampleEditor, Browser, Fx, Settings };
    static constexpr std::array<const char*,10> viewNames{
        "Main", "Arranger", "Sequencer", "Piano Roll", "Drum Grid", "Mixer", "Sample Editor", "Browser", "FX", "Settings"};

public:
    Studio() {
        open.onClick = [this] { choose(); };
        play.onClick = [this] { if (sessionReady) togglePlayback(); };
        stop.onClick = [this] { send(studio::TransportCommandType::Stop); };
        setWantsKeyboardFocus(true);
        juce::MenuBarModel::setMacMainMenu(this);
        deviceError = device.initialiseWithDefaultDevices(0, 2);
        if (deviceError.isEmpty()) device.addAudioCallback(this);
        for (auto* button : {&open, &play, &stop}) {
            button->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff30131c));
            button->setColour(juce::TextButton::buttonOnColourId, red.darker());
            button->setColour(juce::TextButton::textColourOffId, ink);
            addAndMakeVisible(*button);
        }
        constexpr std::array<View,7> navigation{View::Main, View::Sequencer, View::Arranger,
            View::Mixer, View::Fx, View::Browser, View::Settings};
        for (size_t i = 0; i < tabs.size(); ++i) {
            tabs[i].setButtonText(viewNames[size_t(navigation[i])]);
            const auto target = navigation[i];
            tabs[i].onClick = [this, target] { setView(target); };
            addAndMakeVisible(tabs[i]);
        }
        for (auto* button : std::array<juce::Button*,6>{&rollButton, &gridButton, &refreshDevices, &bankButton, &previousBar, &nextBar})
            addChildComponent(*button);
        rollButton.onClick = [this] { setView(View::PianoRoll); };
        gridButton.onClick = [this] { setView(View::DrumGrid); };
        previousBar.onClick = [this] { scrollNoteBars(-1); };
        nextBar.onClick = [this] { scrollNoteBars(1); };
        addChildComponent(noteLaneScroll);
        noteLaneScroll.setRangeLimits(0, 128);
        noteLaneScroll.setCurrentRange(0, 8, juce::dontSendNotification);
        noteLaneScroll.setSingleStepSize(1);
        noteLaneScroll.setTitle("Scroll pitches or pads");
        noteLaneScroll.addListener(this);
        refreshDevices.setButtonText("Refresh outputs");
        refreshDevices.onClick = [this] { refreshAudioOutputs(); };
        audioOutput.onChange = [this] { selectAudioOutput(); };
        bankButton.onClick = [this] {
            activeBank = (activeBank + 1) % 8;
            selectedPad = activeBank * 16;
            inspectPad();
        };
        for (auto* child : std::array<juce::Component*, 8>{
                 &browser, &folder, &up, &openRow, &mixerViewport, &clipChoice, &seekClip, &audioOutput})
            addChildComponent(*child);
        browser.setModel(this);
        browser.setRowHeight(27);
        browser.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff20242c));
        mixerViewport.setViewedComponent(&mixerContent, false);
        mixerViewport.setScrollBarsShown(false, true);
        folder.onClick = [this] { chooseFolder(); };
        up.onClick = [this] { browse(browserRoot.getParentDirectory()); };
        openRow.onClick = [this] { activateBrowserRow(browser.getSelectedRow()); };
        clipChoice.onChange = [this] {
            const auto selected = clipChoice.getSelectedId();
            if (selected > 0) selectClip(project->playlist.clips()[size_t(selected - 1)], true);
        };
        seekClip.onClick = [this] {
            if (const auto* clip = selectedClip()) seekTick(double(clip->position));
        };
        bankButton.setButtonText("Next pad bank");
        addAndMakeVisible(status);
        status.setColour(juce::Label::textColourId, muted);
        status.setText("Open a project from its SD card or copied SamplOS folder.",
                       juce::dontSendNotification);
        if (deviceError.isNotEmpty()) status.setText(deviceError, juce::dontSendNotification);
        refreshMpc();
        browse(studio::sdProjects().isDirectory() ? studio::sdProjects()
            : juce::File::getSpecialLocation(juce::File::userHomeDirectory));
        setView(View::Arranger);
        updateButtons();
        startTimerHz(30);
    }

    ~Studio() override {
        noteLaneScroll.removeListener(this);
        browser.setModel(nullptr);
        controller.reset();
        juce::MenuBarModel::setMacMainMenu(nullptr);
        device.removeAudioCallback(this);
    }

    void load(const juce::File& file) {
        try {
            auto next = inspect(file.getFullPathName().toStdString());
            const auto projects = file.getParentDirectory();
            const auto root = projects.getParentDirectory().getParentDirectory();
            const auto cardRoot = fs::canonical(root.getFullPathName().toStdString());
            const Roots roots{{"/media/SamplOS/", cardRoot}, {"/media/OPENSAMPLOS/", cardRoot},
                              {"/media/OpenSamplOS/", cardRoot}};
            int missing = 0;
            for (const auto& source : next.audio)
                if (!resolves(source, roots)) ++missing;

            const auto sequences = install(next, roots, {}, file.getFullPathName().toStdString());
            project = std::move(next);
            mediaRoots = roots;
            rebuildSessionViews();
            browse(projects);
            setView(View::Arranger);
            title = file.getFileNameWithoutExtension();
            auto detail = juce::String(project->playlist.clips().size()) + " clips"
                + (missing == 0 ? "   /   Media ready"
                                : "   /   " + juce::String(missing) + " unresolved media");
            if (sequences) detail += "   /   XLand parts unavailable";
            if (deviceError.isNotEmpty()) detail = deviceError;
            status.setText(detail, juce::dontSendNotification);
            updateButtons();
            repaint();
        } catch (const std::exception& error) {
            status.setText(juce::String::fromUTF8(error.what()), juce::dontSendNotification);
        }
    }

    bool hasProject() const { return project.has_value(); }

    void resized() override {
        auto tools = getLocalBounds().reduced(16, 0).removeFromBottom(53);
        tools.reduce(0, 10);
        open.setBounds(tools.removeFromLeft(112));
        tools.removeFromLeft(8);
        play.setBounds(tools.removeFromLeft(130));
        tools.removeFromLeft(8);
        stop.setBounds(tools.removeFromLeft(70));
        tools.removeFromLeft(12);
        status.setBounds(tools);
        const auto scaleY = float(getHeight()) / 240.f;
        for (size_t i = 0; i < tabs.size(); ++i) {
            const auto left = int(i * size_t(getWidth()) / tabs.size());
            const auto right = int((i + 1) * size_t(getWidth()) / tabs.size());
            tabs[i].setBounds(left, int(31 * scaleY), right - left, int(15 * scaleY));
        }
        bankButton.setBounds(3 * getWidth() / 4, 2, getWidth() / 4 - 10, int(25 * scaleY));
        auto content = contentArea();
        noteLaneScroll.setBounds(content.getRight() - 14, content.getY() + 73, 14,
                                 std::max(0, content.getHeight() - 79));
        rollButton.setBounds(content.getX() + 285, content.getY() + 3, 88, 28);
        gridButton.setBounds(content.getX() + 376, content.getY() + 3, 88, 28);
        previousBar.setBounds(content.getX() + 472, content.getY() + 3, 54, 28);
        nextBar.setBounds(content.getX() + 529, content.getY() + 3, 54, 28);
        refreshDevices.setBounds(content.getX() + 7, content.getBottom() - 38, 156, 32);
        audioOutput.setBounds(content.getX() + 7, content.getY() + 153,
                              std::min(340, content.getWidth() - 14), 32);
        mixerViewport.setBounds(content.withTrimmedTop(48));
        const int width = std::max(75, (content.getWidth() - 2) / 8);
        mixerContent.setSize(std::max(content.getWidth() - 2, int(strips.size()) * width),
                             std::max(130, content.getHeight() - 63));
        for (size_t i = 0; i < strips.size(); ++i)
            strips[i]->setBounds(int(i) * width, 0, width, mixerContent.getHeight());
        auto bar = content.removeFromTop(35);
        folder.setBounds(bar.removeFromLeft(116).reduced(3));
        up.setBounds(bar.removeFromLeft(64).reduced(3));
        openRow.setBounds(bar.removeFromRight(102).reduced(3));
        clipChoice.setBounds(contentArea().removeFromTop(34).removeFromLeft(270).reduced(3));
        seekClip.setBounds(contentArea().removeFromTop(34).removeFromRight(132).reduced(3));
        browser.setBounds(content.withTrimmedTop(26));
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xff101318));
        {
            juce::Graphics::ScopedSaveState state(g);
            g.addTransform(juce::AffineTransform::scale(float(getWidth()) / 320.f,
                                                        float(getHeight()) / 240.f));
            gradient(g, {0, 0, 320, 29}, juce::Colour(0xff20191f), juce::Colour(0xff08080b));
            g.setColour(red);
            constexpr int pulse[] = {3, 7, 11, 14, 10, 6, 3};
            for (int i = 0; i < 7; ++i) g.fillRect(9 + i * 2, 14 - pulse[i] / 2, 1, pulse[i]);
            g.setFont(juce::FontOptions(16.f));
            g.setColour(ink);
            g.drawText("Sampl", 30, 0, 47, 28, juce::Justification::centredLeft);
            g.setColour(red);
            g.drawText("OS", 70, 0, 30, 28, juce::Justification::centredLeft);
            g.setColour(juce::Colour(0xff423039));
            g.drawVerticalLine(111, 6, 23);
            g.drawVerticalLine(190, 6, 23);
            g.setColour(ink);
            g.setFont(juce::FontOptions(10.f, juce::Font::bold));
            if (project)
                g.drawText(juce::String(project->tempo) + " BPM", 113, 0, 75, 28,
                           juce::Justification::centred);
            g.setColour(mpcConnected ? juce::Colour(0xff72d9a1) : muted);
            g.fillEllipse(200.f, 12.f, 4.f, 4.f);
            g.setFont(juce::FontOptions(6.f));
            g.drawText(studioPaired ? "STUDIO LINK" : controllerArmed ? "MPC WAIT" : mpcConnected ? "MPC USB" : "MPC OFFLINE",
                       207, 0, 53, 28, juce::Justification::centredLeft);
            g.setColour(red);
            g.drawRoundedRectangle(260, 5, 53, 18, 4, 1.f);
            g.setFont(juce::FontOptions(8.f, juce::Font::bold));
            g.drawText("BANK " + juce::String::charToString(juce::juce_wchar('A' + activeBank)), 260, 5, 53, 18,
                       juce::Justification::centred);
            const auto relativeTick = sessionReady && sessionEnd > 0
                ? currentTick() / double(sessionEnd) : 0.0;
            standalone_chrome::drawNavigation(g, activeNav(), int(std::clamp(relativeTick, 0.0, 1.0) * 318));
        }
        auto panel = contentArea().expanded(7, 7);
        gradient(g, panel.toFloat(), juce::Colour(0xff19161d), surface, 8);
        g.setColour(red);
        g.drawRoundedRectangle(panel.toFloat().reduced(0.75f), 8, 1.5f);
        if (view != View::Arranger) {
            paintView(g);
            return;
        }
        clipHits.clear();
        if (!project) return;

        auto body = panel.reduced(10);
        auto info = body.removeFromTop(26);
        g.setColour(project->loopEnabled ? red.brighter() : muted);
        const auto loopLabel = project->loopEnabled
            ? "LOOP ON   " + juce::String(project->loopStart + 1) + "-" + juce::String(project->loopEnd) + " BARS"
            : juce::String("LOOP OFF");
        g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        g.drawText(loopLabel, info, juce::Justification::centredLeft);

        const auto& clips = project->playlist.clips();
        int tracks = 1;
        const auto ticks = barTicks[project->meter];
        double end = double(ticks) * (project->loopEnabled ? project->loopEnd : 1);
        for (const auto& clip : clips) {
            tracks = std::max(tracks, clip.track + 1);
            end = std::max(end, double(clip.position) + double(clip.length));
        }
        end = std::ceil(end / ticks) * ticks;
        const auto headers = body.removeFromLeft(72);
        auto markers = body.removeFromTop(project->markers.empty() ? 0 : 20);
        auto ruler = body.removeFromTop(23);
        rulerHitArea = ruler;
        displayedEnd = end;
        const auto xAt = [&](double tick) {
            return float(body.getX()) + float(tick / end * body.getWidth());
        };
        for (const auto& [bar, name] : project->markers) {
            const auto next = project->markers.upper_bound(bar);
            const auto left = xAt(double(bar) * ticks);
            const auto right = next == project->markers.end() ? float(body.getRight())
                : std::min(float(body.getRight()), xAt(double(next->first) * ticks));
            if (right <= left) continue;
            juce::Rectangle<float> block(left, float(markers.getY()), right - left, float(markers.getHeight() - 2));
            gradient(g, block, juce::Colour(0xff612536), juce::Colour(0xff2b141d));
            g.setColour(ink);
            g.drawFittedText(juce::String::fromUTF8(name.c_str()), block.toNearestInt().reduced(5, 0),
                             juce::Justification::centredLeft, 1);
        }

        const auto row = float(body.getHeight()) / float(tracks);
        for (int track = 0; track < tracks; ++track) {
            const auto y = float(body.getY()) + float(track) * row;
            const auto colour = trackColour(*project, track);
            gradient(g, {float(headers.getX()), y, float(headers.getWidth() - 3), row - 1},
                     juce::Colour(0xff292832), juce::Colour(0xff13141b));
            g.setColour(colour.brighter());
            g.fillRect(float(headers.getX()), y + 1, 3.0f, std::max(1.0f, row - 3));
            if (row >= 15)
                g.drawText("TRACK " + juce::String(track + 1), headers.getX() + 10, int(y),
                           headers.getWidth() - 14, int(row), juce::Justification::centredLeft);
            g.setColour(juce::Colour(track % 2 ? 0xff14141c : 0xff1b1922));
            g.fillRect(float(body.getX()), y, float(body.getWidth()), row - 1);
        }
        if (project->loopEnabled) {
            auto left = xAt(double(project->loopStart) * ticks);
            auto right = xAt(double(project->loopEnd) * ticks);
            g.setColour(red.withAlpha(0.12f));
            g.fillRect(left, float(body.getY()), right - left, float(body.getHeight()));
            g.setColour(red);
            g.fillRect(left, float(ruler.getY()), right - left, 2.0f);
        }
        const auto barWidth = double(body.getWidth()) * ticks / end;
        const auto labelStep = std::max(1.0, std::ceil(28.0 / barWidth));
        const auto gridStep = std::max(1.0, std::ceil(6.0 / barWidth));
        for (double bar = 0; bar * ticks < end; bar += gridStep) {
            const auto x = xAt(bar * ticks);
            g.setColour(juce::Colour(0xff40343e));
            g.drawVerticalLine(int(x), float(ruler.getBottom() - 4), float(body.getBottom()));
            if (barWidth >= 38) {
                g.setColour(juce::Colour(0xff302632));
                for (int beat = 1; beat < 4; ++beat)
                    g.drawVerticalLine(int(x + barWidth * beat / 4), float(body.getY()), float(body.getBottom()));
            }
        }
        g.setColour(muted);
        g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        for (double bar = 0; bar * ticks < end; bar += labelStep)
            g.drawText(juce::String(int64_t(bar) + 1), int(xAt(bar * ticks)) + 3,
                       ruler.getY() + 1, 28, ruler.getHeight() - 4, juce::Justification::centredLeft);

        for (const auto& clip : clips) {
            const auto position = clip.id == draggedClip ? dragPosition : clip.position;
            const auto x = xAt(double(position));
            const auto right = xAt(double(position) + double(clip.length));
            const auto y = float(body.getY()) + float(clip.track) * row;
            const juce::Rectangle<float> block(x + 1, y + 2, std::max(1.0f, right - x - 2),
                                               std::max(1.0f, row - 5));
            clipHits.emplace_back(clip.id, block);
            const auto colour = trackColour(*project, clip.track);
            gradient(g, block, colour.brighter(0.35f), colour.darker(0.42f), 3.0f);
            g.setColour(clip.id == selectedClipId ? gold : colour.brighter(0.52f));
            g.drawRoundedRectangle(block.reduced(0.5f), 3.0f, 1.0f);
            if (block.getWidth() < 28 || row < 18) continue;
            const auto label = clip.kind == Kind::Audio
                ? juce::String::fromUTF8(fs::path(clip.source).stem().string().c_str())
                : "SEQ " + juce::String(opensampl_playlist::sequenceIndex(clip.source) + 1);
            g.setColour(ink);
            g.drawFittedText(label, block.toNearestInt().reduced(6, 2),
                             juce::Justification::centredLeft, 1);
        }
        if (sessionReady) {
            const auto tick = currentTick();
            const auto position = xAt(std::clamp(tick, 0.0, end));
            g.setColour(gold);
            g.fillRect(position, float(ruler.getBottom() - 3), 1.5f, float(body.getHeight() + 3));
            constexpr int beats[] = {4, 2, 3, 5, 6, 7, 9, 12, 3};
            const auto bar = int64_t(tick / ticks);
            const auto beat = int((tick - double(bar) * ticks) * beats[project->meter] / ticks);
            g.drawText("BAR " + juce::String(bar + 1) + "   BEAT " + juce::String(beat + 1),
                       info, juce::Justification::centredRight);
        }
    }

    bool keyPressed(const juce::KeyPress& key) override {
        if (view == View::PianoRoll && (key == juce::KeyPress::deleteKey ||
            key == juce::KeyPress::backspaceKey) && pickedNote()) {
            commitPianoNote(std::nullopt);
            return true;
        }
        if (!sessionReady) return false;
        if (key == juce::KeyPress::spaceKey) togglePlayback();
        else if (key == juce::KeyPress::homeKey) send(Command::Seek);
        else return false;
        return true;
    }

    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override {
        if (!isNoteView() || !selectedPattern() || !contentArea().contains(event.getPosition())) {
            juce::Component::mouseWheelMove(event, wheel);
            return;
        }
        const bool horizontal = event.mods.isShiftDown() || std::abs(wheel.deltaX) > std::abs(wheel.deltaY);
        const float delta = horizontal
            ? (std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY)
            : wheel.deltaY;
        if (delta == 0.f) return;
        auto& remainder = horizontal ? barWheelRemainder : laneWheelRemainder;
        const int direction = delta > 0.f ? 1 : -1;
        int steps = direction;
        if (wheel.isSmooth) {
            if (remainder * delta < 0.f) remainder = 0.f;
            remainder += delta * (horizontal ? 3.f : 8.f);
            steps = int(remainder);
            remainder -= float(steps);
        } else {
            remainder = 0.f;
        }
        if (!steps) return;
        if (horizontal) scrollNoteBars(-steps);
        else setNoteLaneStart(noteLaneStart() + (view == View::PianoRoll ? steps : -steps));
    }

    void mouseDown(const juce::MouseEvent& event) override {
        if (view == View::Main) {
            for (size_t pad = 0; pad < padButtons.size(); ++pad) {
                if (!padButtons[pad].contains(event.getPosition())) continue;
                selectedPad = activeBank * 16 + int(pad);
                inspectPad();
                break;
            }
        }
        if (view == View::Arranger && project) {
            if (rulerHitArea.contains(event.getPosition())) {
                const auto fraction = double(event.x - rulerHitArea.getX()) / rulerHitArea.getWidth();
                seekTick(fraction * displayedEnd);
            } else if (const auto* clip = clipAt(event.position)) {
                selectClip(*clip, false);
                draggedClip = clip->id;
                dragPosition = clip->position;
            }
        } else if (view == View::PianoRoll && noteGrid.contains(event.getPosition())) {
            grabKeyboardFocus();
            selectPianoNote(noteAt(event.position));
        } else if (view == View::DrumGrid || view == View::Sequencer) {
            if (event.getNumberOfClicks() == 1) editNote(event.getPosition());
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override {
        if (view == View::PianoRoll) {
            if (event.mouseWasDraggedSinceMouseDown()) dragPianoNote(event.getOffsetFromDragStart());
            return;
        }
        if (view != View::Arranger || !draggedClip || !project || !event.mouseWasDraggedSinceMouseDown()) return;
        const auto* clip = project->playlist.find(draggedClip);
        if (!clip || rulerHitArea.getWidth() <= 0) return;
        const auto delta = displayedEnd * event.getDistanceFromDragStartX() / rulerHitArea.getWidth();
        dragPosition = std::max<int64_t>(0, int64_t(std::llround((double(clip->position) + delta) / 256.0)) * 256);
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override {
        if (view == View::PianoRoll) {
            if (pianoGhost) commitPianoNote(std::exchange(pianoGhost, std::nullopt));
            return;
        }
        const auto id = std::exchange(draggedClip, uint64_t(0));
        if (project) {
            if (const auto* clip = project->playlist.find(id))
                moveSessionClip(id, dragPosition, clip->track);
        }
        repaint();
    }

    bool moveSessionClip(uint64_t id, int64_t position, int track) {
        if (!project || !viewArrangement || !viewArrangement->track(track)) return false;
        const auto* clip = project->playlist.find(id);
        if (!clip || (clip->position == position && clip->track == track)) return false;
        position = std::clamp<int64_t>(position, 0, INT64_MAX - clip->length);
        auto edited = std::make_shared<studio::Arrangement>(*viewArrangement);
        auto playlist = project->playlist;
        if (!playlist.move(id, position, track) || !edited->clips.move(id, position, track) ||
            !publishEdit(std::move(edited))) return false;
        project->playlist = std::move(playlist);
        clipsDirty = true;
        status.setText("Clip moved in session", juce::dontSendNotification);
        repaint();
        return true;
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override {
        if (view == View::PianoRoll) {
            if (noteGrid.contains(event.getPosition()) && !noteAt(event.position))
                editNote(event.getPosition(), true);
            return;
        }
        if (view != View::Arranger) return;
        if (const auto* clip = clipAt(event.position)) {
            selectClip(*clip, true);
            setView(clip->kind == Kind::Audio ? View::SampleEditor : View::PianoRoll);
        }
    }

private:
    using Command = studio::TransportCommandType;

    juce::StringArray getMenuBarNames() override { return {"File", "View", "MPC", "Help"}; }

    juce::PopupMenu getMenuForIndex(int menu, const juce::String&) override {
        juce::PopupMenu items;
        if (menu == 0) {
            items.addItem(1, "New");
            items.addItem(2, "Open...");
            items.addItem(3, "Import Audio...");
        } else if (menu == 1) {
            for (size_t i = 0; i < viewNames.size(); ++i)
                items.addItem(20 + int(i), viewNames[i], true, size_t(view) == i);
        } else if (menu == 2) {
            items.addItem(5, "Studio Controller Link", mpcConnected || controllerArmed, controllerArmed);
            items.addItem(6, "Open SD Projects...", studio::sdProjects().isDirectory());
        } else {
            items.addItem(4, "About SamplOS Studio");
        }
        return items;
    }

    void menuItemSelected(int item, int) override {
        if (item >= 20 && item < 20 + int(viewNames.size())) {
            setView(View(item - 20));
        } else if (item == 1) {
            detachSession();
            project.reset();
            viewArrangement.reset();
            kitPaths.clear();
            sourceInserts = {};
            mediaRoots.clear();
            rebuildSessionViews();
            setView(View::Main);
            title = "New session";
            status.setText("Import a WAV from File > Import Audio.", juce::dontSendNotification);
            updateButtons();
            repaint();
        } else if (item == 2) {
            choose();
        } else if (item == 3) {
            chooseAudio();
        } else if (item == 5) {
            toggleMpc();
        } else if (item == 6) {
            choose(studio::sdProjects());
        } else if (item == 4) {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,
                "About SamplOS Studio", "SamplOS Studio\nShared SamplOS arrangement engine");
        }
    }

    void audioDeviceAboutToStart(juce::AudioIODevice* output) override {
        engine.prepare(output->getCurrentSampleRate());
    }
    void audioDeviceStopped() override {}
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const* output,
                                          int channels, int frames,
                                          const juce::AudioIODeviceCallbackContext&) override {
        engine.render(output, channels, frames);
    }

    void detachSession() {
        device.removeAudioCallback(this);
        engine.install({}, 120, {});
        if (deviceError.isEmpty()) device.addAudioCallback(this);
        sessionReady = false;
    }

    bool install(const Project& next, const Roots& roots, const fs::path& imported = {},
                 const fs::path& projectPath = {}) {
        auto arrangement = std::make_shared<studio::Arrangement>();
        int64_t endTick = 0;
        std::map<std::string, studio::AudioAsset> assets;
        std::map<std::pair<int, std::string>, triad3::Patch> patches;
        auto kits = std::make_shared<studio::Kits>();
        bool hasXland = false;
        const auto loadAsset = [&](const std::string& source) {
            auto path = imported;
            if (path.empty()) {
                path = resolveMedia(source, roots);
                if (path.empty()) throw std::runtime_error("Missing media: " + source);
            }
            studio::AudioAsset asset;
            if (!studio::loadWavAsset(path.string(), asset, 48000u * 60u * 5u))
                throw std::runtime_error("Could not decode WAV: " + path.filename().string());
            return asset;
        };
        auto canonical = next.playlist;
        const bool hasPatterns = std::any_of(canonical.clips().begin(), canonical.clips().end(),
            [](const auto& clip) { return clip.kind == Kind::Pattern; });
        studio::SequenceData data;
        if (hasPatterns) {
            data = studio::readSequences(projectPath, next.version);
            std::array<int,32> types;
            types.fill(int(studio::TrackType::Mixed));
            std::array<int,128> timing;
            for (size_t i = 0; i < timing.size(); ++i) timing[i] = barTicks[data.meters[i]];
            for (auto clip : next.playlist.clips()) {
                if (clip.kind != Kind::Pattern) continue;
                const int index = opensampl_playlist::sequenceIndex(clip.source);
                studio::require(index >= 0, "Invalid sequence reference");
                clip.source = "pattern-" + std::to_string(index + 1);
                studio::require(canonical.update(clip.id, clip), "Invalid sequence clip");
            }
            const auto extracted = studio::extractLegacyMidiPatterns(canonical, types, data.notes, &data.bars, &timing);
            if (!extracted.ok) throw std::runtime_error(extracted.error);
            for (const auto& pattern : extracted.patterns)
                studio::require(arrangement->addPattern(pattern), "Invalid arrangement pattern");
            arrangement->swingPercent = data.swing;
        }
        std::map<std::pair<int,int>, std::shared_ptr<const studio::DrumSample>> samples;
        for (const auto& clip : canonical.clips()) {
            if (!arrangement->track(clip.track)) {
                auto track = clip.track < 32 ? data.mixer[size_t(clip.track)] : studio::Track{};
                track.id = clip.track;
                track.type = studio::TrackType::Mixed;
                track.name = "Track " + std::to_string(clip.track + 1);
                studio::require(arrangement->addTrack(track), "Invalid arrangement track");
            }
            studio::require(clip.position <= INT64_MAX - clip.length && arrangement->addClip(clip),
                            "Invalid arrangement clip");
            endTick = std::max(endTick, clip.position + clip.length);
            if (clip.kind == Kind::Audio) {
                if (!assets.count(clip.source)) assets.emplace(clip.source, loadAsset(clip.source));
                continue;
            }
            const auto index = opensampl_playlist::sequenceIndex(clip.source);
            if (data.xland[size_t(index)]) {
                hasXland = true;
                continue;
            }
            if (const auto& patch = data.patches[size_t(index)]) {
                patches.emplace(std::make_pair(clip.track, clip.source), *patch);
                continue;
            }
            const auto& pads = data.pads[size_t(index)];
            if (pads.empty()) continue;
            for (size_t lane = 0; lane < pads.size(); ++lane) {
                const auto& pad = pads[size_t(lane)];
                if (pad.path.empty() || pad.muted) continue;
                auto cached = samples.find({index, lane});
                if (cached == samples.end()) {
                    auto sample = std::make_shared<studio::DrumSample>(pad.settings);
                    auto audio = loadAsset(pad.path);
                    sample->stereo = std::move(audio.interleavedStereo);
                    sample->sampleRate = audio.sampleRate;
                    sample->sourcePad = lane;
                    sample->sourcePattern = index;
                    cached = samples.emplace(std::make_pair(index, lane), std::move(sample)).first;
                }
                kits->emplace(std::make_tuple(index, clip.track, lane), cached->second);
            }
        }
        // A move to another track preserves the source's drums and instrument.
        const auto originalPatches = patches;
        for (const auto& entry : originalPatches)
            for (const auto& track : arrangement->tracks)
                patches.try_emplace({track.id, entry.first.second}, entry.second);
        for (const auto& [key, sample] : samples)
            for (const auto& track : arrangement->tracks)
                kits->try_emplace({key.first, track.id, key.second}, sample);
        arrangement->clips = std::move(canonical);
        device.removeAudioCallback(this);
        const int64_t ticks = barTicks[next.meter];
        viewArrangement = arrangement;
        kitPaths.clear();
        for (size_t seq = 0; seq < data.pads.size(); ++seq) {
            if (data.pads[seq].empty()) continue;
            auto& kit = kitPaths[int(seq)];
            for (size_t pad = 0; pad < kit.size(); ++pad) kit[pad] = data.pads[seq][pad].path;
        }
        sourceInserts = data.inserts;
        sequenceBars = data.bars;
        engine.install(std::move(arrangement), next.tempo, std::move(assets), endTick,
                       next.loopEnabled ? next.loopStart * ticks : -1,
                       next.loopEnabled ? next.loopEnd * ticks : -1, std::move(kits), patches);
        if (deviceError.isEmpty()) device.addAudioCallback(this);
        sessionEnd = endTick;
        sessionReady = deviceError.isEmpty();
        return hasXland;
    }

    void chooseAudio() {
        if (project) {
            status.setText("Use File > New before importing a WAV into a new session.", juce::dontSendNotification);
            return;
        }
        chooser = std::make_unique<juce::FileChooser>("Import WAV", juce::File{}, "*.wav");
        chooser->launchAsync(juce::FileBrowserComponent::openMode |
                             juce::FileBrowserComponent::canSelectFiles,
            [this](const juce::FileChooser& selected) {
                const auto file = selected.getResult();
                if (!file.existsAsFile()) return;
                importAudio(file);
            });
    }

public:
    void importAudio(const juce::File& file) {
        try {
            studio::AudioAsset asset;
            const auto path = file.getFullPathName().toStdString();
            if (!studio::loadWavAsset(path, asset, 48000u * 60u * 5u))
                throw std::runtime_error("Could not decode WAV");
            Project next;
            next.tempo = 120;
            opensampl_playlist::Clip clip;
            clip.kind = Kind::Audio;
            clip.source = path;
            clip.length = clip.sourceLength = clip.loopLength = std::max<int64_t>(
                1, int64_t(std::ceil(double(asset.frames()) * 2048 / asset.sampleRate)));
            if (!next.playlist.add(clip)) throw std::runtime_error("Could not create audio clip");
            install(next, {}, path);
            project = std::move(next);
            mediaRoots.clear();
            rebuildSessionViews();
            setView(View::Arranger);
            title = file.getFileNameWithoutExtension();
            status.setText(deviceError.isEmpty() ? juce::String("Imported WAV") : deviceError,
                           juce::dontSendNotification);
            updateButtons();
            grabKeyboardFocus();
            repaint();
        } catch (const std::exception& error) {
            status.setText(juce::String::fromUTF8(error.what()), juce::dontSendNotification);
        }
    }

    void beginSmokePlayback() { if (sessionReady) send(Command::Play); }
    bool smokeAudioStarted() const {
        return engine.playing.load() && engine.position.load() > 0 && engine.producedSignal.load();
    }
    bool enableMpcTransport() {
        if (!controllerArmed) toggleMpc();
        return controller != nullptr;
    }
    bool smokeSessionEdits() {
        if (!sessionReady || !selectedPattern()) return false;
        const auto* clip = selectedClip();
        const auto id = clip->id;
        const auto position = clip->position;
        draggedClip = id;
        dragPosition = position + 256;
        const juce::MouseEvent event(juce::Desktop::getInstance().getMainMouseSource(), {},
           {}, 0.f, 0.f, 0.f, 0.f, 0.f, this, this, {}, {}, {}, 1, true);
        mouseUp(event);
        if (!viewArrangement->clips.find(id) ||
            viewArrangement->clips.find(id)->position != position + 256 ||
            project->playlist.find(id)->position != position + 256) return false;
        setView(View::DrumGrid);
        juce::Image image(juce::Image::ARGB, getWidth(), getHeight(), true);
        juce::Graphics graphics(image);
        paintEntireComponent(graphics, true);
        if (noteGrid.isEmpty() || !noteLaneScroll.isVisible()) return false;
        const auto location = noteGrid.getCentre().toFloat();
        const juce::MouseEvent wheelEvent(juce::Desktop::getInstance().getMainMouseSource(),
           location, {}, 0.f, 0.f, 0.f, 0.f, 0.f, this, this, {}, location, {}, 1, false);
        const auto startLane = noteLaneStart();
        mouseWheelMove(wheelEvent, {0.f, -1.f, false, false, false});
        if (noteLaneStart() != startLane + 1) return false;
        if (noteBarCount > 1) {
            mouseWheelMove(wheelEvent, {-1.f, 0.f, false, false, false});
            if (noteBar != 1) return false;
        }
        setView(View::PianoRoll);
        paintEntireComponent(graphics, true);
        const auto firstPitch = noteLaneStart();
        mouseWheelMove(wheelEvent, {0.f, 1.f, false, false, false});
        if (noteLaneStart() != firstPitch + 1) return false;
        scrollBarMoved(&noteLaneScroll, 0.0);
        if (noteLaneStart() != 120) return false;
        scrollBarMoved(&noteLaneScroll, 120.0);
        if (noteLaneStart() != 0) return false;
        setView(View::DrumGrid);
        paintEntireComponent(graphics, true);
        const auto count = selectedPattern()->notes.size();
        editNote({noteGrid.getX() + noteGrid.getWidth() / 32,
                  noteGrid.getY() + noteGrid.getHeight() / 16});
        if (selectedPattern()->notes.size() == count) return false;
        setView(View::PianoRoll);
        scrollNoteBars(-noteBar);
        setNoteLaneStart(defaultNoteLaneStart(*selectedPattern()));
        paintEntireComponent(graphics, true);
        if (noteHits.empty()) return false;
        const auto notePoint = noteHits.back().second.getCentre();
        const auto noteIndex = noteAt(notePoint);
        if (!noteIndex) return false;
        const auto noteCount = selectedPattern()->notes.size();
        const auto original = selectedPattern()->notes[*noteIndex];
        const juce::MouseEvent noteEvent(juce::Desktop::getInstance().getMainMouseSource(),
           notePoint, juce::ModifierKeys::leftButtonModifier, 0.f, 0.f, 0.f, 0.f, 0.f,
           this, this, {}, notePoint, {}, 1, false);
        mouseDown(noteEvent);
        if (!pickedNote() || selectedPattern()->notes.size() != noteCount) return false;
        dragPianoNote({25, -noteGrid.getHeight() / 8});
        mouseUp(noteEvent);
        if (!pickedNote() || pickedNote()->start <= original.start ||
            pickedNote()->pitch != original.pitch + 1 || pickedNote()->duration != original.duration ||
            selectedPattern()->notes.size() != noteCount) return false;
        if (!keyPressed(juce::KeyPress(juce::KeyPress::deleteKey)) ||
            selectedPattern()->notes.size() != noteCount - 1) return false;
        const auto track = unsigned(selectedClip()->track);
        setView(View::Mixer);
        using opensampl_controller::MixerAction;
        applyMpcMixerEdit({track, MixerAction::Level, 100});
        applyMpcMixerEdit({track, MixerAction::Pan, 0});
        const auto beforeMute = engine.mixer[track].mute.load();
        applyMpcMixerEdit({track, MixerAction::Mute, 0});
        if (engine.mixer[track].trim.load() < 1.5f || engine.mixer[track].balance.load() != -1.f ||
            engine.mixer[track].mute.load() == beforeMute || mixerTrack != int(track)) return false;
        if (viewArrangement->tracks.size() > 1) {
            const auto destination = viewArrangement->tracks[1].id;
            if (destination != int(track) &&
                (!moveSessionClip(id, position + 512, destination) ||
                 viewArrangement->clips.find(id)->track != destination)) return false;
        }
        setView(View::Settings);
        std::cout << "CoreAudio outputs: " << audioOutputNames.joinIntoString(", ") << std::endl;
        return !audioOutputNames.isEmpty();
    }

    bool smokeViews(const juce::File& sample) {
        if (!hasProject() || strips.empty() || browserFiles.isEmpty() || clipChoice.getNumItems() == 0)
            return false;
        bool painted = true;
        for (size_t i = 0; i < viewNames.size(); ++i) {
            setView(View(i));
            if (view == View::SampleEditor) {
                readWave(sample);
                painted = painted && !waveform.empty();
            }
            juce::Image image(juce::Image::ARGB, getWidth(), getHeight(), true);
            juce::Graphics graphics(image);
            paintEntireComponent(graphics, true);
            painted = painted && image.getPixelAt(0, 0).getAlpha() != 0;
            const auto directory = juce::SystemStats::getEnvironmentVariable("OPENSAMPL_VIEW_CAPTURE", {});
            if (juce::File::isAbsolutePath(directory)) {
                const auto file = juce::File(directory).getChildFile(juce::String(viewNames[i]) + ".png");
                juce::FileOutputStream stream(file);
                if (stream.openedOk()) {
                    stream.setPosition(0);
                    stream.truncate();
                    juce::PNGImageFormat format;
                    painted = format.writeImageToStream(image, stream) && painted;
                } else painted = false;
            }
        }
        return painted;
    }
    bool smokeMpc() {
        return mpcConnected && studio::sdProjects().isDirectory() && toggleMpc();
    }

private:
    double currentTick() const {
        return double(engine.position.load()) * project->tempo * opensampl_playlist::ticksPerBeat /
            (60.0 * engine.rate.load());
    }

    void send(Command command, int64_t frame = 0) {
        if (sessionReady && !engine.send({command, frame}))
            status.setText("Transport command queue full", juce::dontSendNotification);
    }

    void togglePlayback() {
        if (engine.playing.load()) send(Command::Pause);
        else {
            if (currentTick() + 1 >= double(sessionEnd)) send(Command::Seek);
            send(Command::Play);
        }
    }

    void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& message) override {
        using namespace opensampl_controller;
        if (const auto packet = decode(message.getRawData(), size_t(message.getRawDataSize()))) {
            if (packet->op == Op::Ready) receivedReady.store(true, std::memory_order_release);
            else if (packet->op == Op::Exit) receivedExit.store(true, std::memory_order_release);
            else if (packet->op == Op::View) requestedView.store(int(packet->tick));
            else if (packet->op == Op::MoveClip) receivedClipMove.store(packet->tick);
            else if (packet->op == Op::ClipPlacement) receivedPlacement.store(packet->tick + 1);
            else if (packet->op == Op::Select && packet->tick <= 256)
                receivedSelection.store(int(packet->tick));
            else if (packet->op == Op::MixerEdit) receivedMixerEdit.store(packet->tick + 1);
            else if (packet->op == Op::MixerTrack) receivedMixerTrack.store(int(packet->tick));
            else if (packet->op == Op::ToggleNote) requestedNote.store(int(packet->tick));
            else if (packet->op == Op::Step) requestedStep.fetch_add(packet->tick ? 1 : -1);
            else if (packet->op == Op::Ack) clipAck.store(packet->tick);
            else if (packet->op == Op::NotesAck) noteAck.store(packet->tick);
            else if (packet->op == Op::Play || packet->op == Op::Stop)
                studioMidi.store(packet->op == Op::Play ? int(Command::Play) : int(Command::Stop),
                                 std::memory_order_release);
            return;
        }
        if (const auto command = studio::midiTransport(message))
            pendingMidi.store(int(*command), std::memory_order_release);
    }

    void refreshMpc() {
        const bool attached = studio::mpcUsbAttached();
        if (attached != mpcConnected) {
            mpcConnected = attached;
            if (!attached) closeMpc();
            nextMidiRetry = {};
            menuItemsChanged();
            repaint();
        }
        const auto now = std::chrono::steady_clock::now();
        if (mpcConnected && controllerArmed && !studioPaired && now >= nextMidiRetry) {
            // USB reconfiguration can invalidate CoreMIDI endpoint references
            // without the USB device staying absent long enough to be polled.
            if (!receivedReady.load(std::memory_order_acquire)) {
                closeMpc();
                openMpcPorts();
            }
            nextMidiRetry = now + std::chrono::seconds(3);
        }
    }

    void closeMpc() {
        controller.reset();
        controllerOutput.reset();
        pendingMidi.store(-1);
        studioMidi.store(-1);
        receivedReady.store(false);
        receivedExit.store(false);
        requestedStep.store(0);
        requestedView.store(-1);
        requestedNote.store(-1);
        receivedClipMove.store(0);
        receivedPlacement.store(0);
        receivedSelection.store(-1);
        receivedMixerEdit.store(0);
        receivedMixerTrack.store(-1);
        if (studioPaired) send(Command::Stop);
        studioPaired = false;
        reportedSnapshot = false;
    }

    bool openMpcPorts() {
        for (const auto& input : juce::MidiInput::getAvailableDevices()) {
            if (!input.name.containsIgnoreCase("MPC Sample")) continue;
            controller = juce::MidiInput::openDevice(input.identifier, this);
            if (controller) {
                controller->start();
                break;
            }
        }
        for (const auto& output : juce::MidiOutput::getAvailableDevices()) {
            if (!output.name.containsIgnoreCase("MPC Sample")) continue;
            controllerOutput = juce::MidiOutput::openDevice(output.identifier);
            if (controllerOutput) break;
        }
        if (controller && controllerOutput) return true;
        closeMpc();
        return false;
    }

    bool toggleMpc() {
        controllerArmed = !controllerArmed;
        if (!controllerArmed) closeMpc();
        else {
            mpcConnected = studio::mpcUsbAttached();
            const bool available = mpcConnected && openMpcPorts();
            status.setText(available ? "Waiting for MPC Controller Mode"
                                     : "Waiting for bidirectional MPC USB MIDI",
                           juce::dontSendNotification);
            nextMidiRetry = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        }
        menuItemsChanged();
        repaint();
        return controller != nullptr;
    }

    void timerCallback() override {
        if (++connectionPoll >= 30) {
            connectionPoll = 0;
            refreshMpc();
        }
        using namespace opensampl_controller;
        const auto now = std::chrono::steady_clock::now();
        if (receivedReady.exchange(false) && controllerOutput) {
            if (!studioPaired) {
                clipsDirty = notesDirty = true;
                clipAck.store(0);
                noteAck.store(0);
                reportedSnapshot = false;
                status.setText("MPC paired. Sending Studio session.", juce::dontSendNotification);
                std::cout << "MPC controller paired" << std::endl;
                repaint();
            }
            studioDeadline = now + std::chrono::seconds(1);
            studioPaired = true;
        }
        if (receivedExit.exchange(false) || (studioPaired && now >= studioDeadline)) {
            send(Command::Stop);
            studioPaired = false;
            nextMidiRetry = now + std::chrono::seconds(1);
            status.setText("Waiting for MPC Controller Mode", juce::dontSendNotification);
            repaint();
        }
        const int studioCommand = studioMidi.exchange(-1);
        int command = pendingMidi.exchange(-1, std::memory_order_acq_rel);
        if (studioPaired) {
            command = studioCommand;
            const auto tick = sessionReady ? uint32_t(std::clamp(currentTick(), 0.0, double(maxTick))) : 0;
            sendController(encode({Op::State, sessionReady && engine.playing.load(), tick}));
            updateControllerSession(now);
        } else {
            requestedStep.exchange(0);
            requestedView.exchange(-1);
            requestedNote.exchange(-1);
            receivedClipMove.exchange(0);
            receivedPlacement.exchange(0);
            receivedSelection.exchange(-1);
            receivedMixerEdit.exchange(0);
            receivedMixerTrack.exchange(-1);
        }
        if (command >= 0 && controller) {
            ++midiReceived;
            if (sessionReady) {
                send(Command(command));
                status.setText(command == int(Command::Stop) ? "MPC: Stop" : "MPC: Play",
                               juce::dontSendNotification);
            } else {
                status.setText("MPC transport received. Open a playable project first.",
                               juce::dontSendNotification);
            }
            repaint();
        }
        updateButtons();
        if (view == View::Mixer)
            for (auto& strip : strips) strip->repaint();
        if (sessionReady) repaint();
    }

    template <size_t size>
    void sendController(const std::array<uint8_t,size>& packet) {
        controllerOutput->sendMessageNow(juce::MidiMessage(packet.data(), int(size)));
    }

    const studio::Pattern* selectedPattern() const {
        const auto* clip = selectedClip();
        return clip && clip->kind == Kind::Pattern && viewArrangement
            ? viewArrangement->pattern("pattern-" +
                std::to_string(opensampl_playlist::sequenceIndex(clip->source) + 1))
            : nullptr;
    }

    void updateControllerSession(std::chrono::steady_clock::time_point now) {
        using namespace opensampl_controller;
        const int target = requestedView.exchange(-1);
        if (target >= 0 && target < int(viewNames.size())) setView(View(target));
        const int noteRequest = requestedNote.exchange(-1);
        if (noteRequest >= 0 && noteRequest < 128 && isNoteView()) {
            if (const auto* pattern = selectedPattern()) {
                // The MPC still shows its original eight-lane window.
                const int low = defaultNoteLaneStart(*pattern, true);
                const int row = noteRequest / 16;
                const int lane = low + (view == View::PianoRoll ? 7 - row : row);
                editNoteCell(lane, noteRequest % 16);
            }
        }
        const auto step = requestedStep.exchange(0);
        if (project && !project->playlist.clips().empty() && step) {
            const auto& all = project->playlist.clips();
            const auto index = std::clamp(clipChoice.getSelectedId() - 1 + std::clamp(step, -256, 256),
                                          0, int(all.size()) - 1);
            selectClip(all[size_t(index)], true);
        }

        const int selection = receivedSelection.exchange(-1);
        const auto placement = receivedPlacement.exchange(0);
        if (view == View::Arranger && project) {
            if (selection == 0) {
                selectedClipId = 0;
                clipChoice.setSelectedId(0, juce::dontSendNotification);
                notesDirty = true;
                repaint();
            } else if (selection > 0 && size_t(selection) <= project->playlist.clips().size()) {
                selectClip(project->playlist.clips()[size_t(selection - 1)], true);
            }
            if (placement) {
                if (const auto target = unpackClipPlacement(placement - 1)) {
                    const auto& clips = project->playlist.clips();
                    if (target->selection <= clips.size()) {
                        const auto clip = clips[target->selection - 1];
                        const auto tick = opensampl_arranger::grabbedClipPosition(
                            target->bar, barTicks[project->meter], clip.position);
                        moveSessionClip(clip.id, tick, target->track);
                    }
                }
            }
            if (const auto move = unpackClipMove(receivedClipMove.exchange(0))) {
                const auto& clips = project->playlist.clips();
                if (move->selection <= clips.size()) {
                    const auto& clip = clips[move->selection - 1];
                    const auto tick = clip.position + (move->acrossTracks ? 0 :
                        int64_t(move->delta) * barTicks[project->meter]);
                    const int track = move->acrossTracks ? clip.track + move->delta : clip.track;
                    moveSessionClip(clip.id, tick, track);
                }
            }
        } else receivedClipMove.store(0);

        const int newTrack = receivedMixerTrack.exchange(-1);
        const auto mixerEdit = receivedMixerEdit.exchange(0);
        if (view == View::Mixer && viewArrangement) {
            if (newTrack >= 0 && newTrack < 32) focusMixerTrack(newTrack, true);
            if (mixerEdit)
                if (const auto edit = unpackMixerEdit(mixerEdit - 1)) applyMpcMixerEdit(*edit);
        }

        if (clipsDirty) {
            std::vector<opensampl_controller::Clip> clips;
            if (project) for (const auto& clip : project->playlist.clips()) {
                if (clips.size() >= maxSnapshotClips) break;
                clips.push_back({uint8_t(clip.track), uint8_t(clip.kind),
                    uint32_t(std::min<int64_t>(clip.position, (1 << 21) - 1)),
                    uint32_t(std::min<int64_t>(clip.length, (1 << 21) - 1))});
            }
            clipSync.replace(std::move(clips));
            clipsDirty = false;
        }
        if (notesDirty) {
            std::vector<opensampl_controller::Clip> notes;
            if (const auto* pattern = selectedPattern()) {
                // Send the complete lane range, even for notes outside this bar,
                // by keeping their positions outside the controller viewport.
                const auto start = int64_t(noteBar) * pattern->length / noteBarCount;
                const auto end = int64_t(noteBar + 1) * pattern->length / noteBarCount;
                uint8_t topPad = 0, topPitch = 60;
                for (const auto& note : pattern->notes) {
                    topPad = std::max(topPad, uint8_t(std::max(0, note.sourcePad)));
                    topPitch = std::max(topPitch, uint8_t(note.pitch));
                    if (notes.size() >= maxSnapshotClips - 1 || note.start >= end ||
                        note.start + note.duration <= start) continue;
                    const auto time = std::max(note.start, start);
                    notes.push_back({uint8_t(std::max(0, note.sourcePad)), uint8_t(note.pitch),
                        uint32_t(time - start), uint32_t(std::min(end, note.start + note.duration) - time),
                        uint8_t(note.velocity)});
                }
                notes.push_back({topPad, topPitch, uint32_t(end - start), 1, 1});
            }
            noteSync.replace(std::move(notes));
            notesDirty = false;
        }

        clipSync.acknowledge(clipAck.exchange(0));
        noteSync.acknowledge(noteAck.exchange(0));
        if (!reportedSnapshot && clipSync.isConfirmed() && noteSync.isConfirmed()) {
            reportedSnapshot = true;
            status.setText("MPC received Studio session", juce::dontSendNotification);
            std::cout << "MPC acknowledged arrangement and note states" << std::endl;
            repaint();
        }
        sendController(encode({Op::View, false, uint32_t(view)}));
        sendController(encode({Op::Select, false, uint32_t(std::max(0, clipChoice.getSelectedId()))}));
        if (project) {
            sendController(encode({Op::Tempo, false, uint32_t(project->tempo)}));
            sendController(encode({Op::Meter, false, uint32_t(project->meter)}));
        }
        if (viewArrangement) {
            if (view == View::Mixer)
                sendController(encode({Op::MixerTrack, false, uint32_t(mixerTrack)}));
            const int first = view == View::Mixer ? mixerTrack / 8 * 8 : 0;
            const auto encodeControl = [](float value) {
                return uint32_t(std::lround(std::clamp(value, 0.f, 1.f) * 127.f));
            };
            for (int track = first; track < first + 8; ++track) {
                const auto* saved = viewArrangement->track(track);
                const auto& live = engine.mixer[size_t(track)];
                const auto gain = saved ? live.trim.load() : 0.f;
                const auto mix = uint32_t(track) | (encodeControl(gain / 2.f) << 5) |
                    (encodeControl((live.balance.load() + 1.f) / 2.f) << 12) |
                    (uint32_t(live.mute.load()) << 19) | (uint32_t(live.solo.load()) << 20);
                const auto peaks = uint32_t(track) | (encodeControl(live.peakLeft.load()) << 5) |
                    (encodeControl(live.peakRight.load()) << 12);
                sendController(encode({Op::Mix, false, mix}));
                if (view == View::Mixer) sendController(encode({Op::Peaks, false, peaks}));
            }
        }
        if (const auto* pattern = selectedPattern())
            sendController(encode({Op::PatternLength, false, uint32_t(
                int64_t(noteBar + 1) * pattern->length / noteBarCount -
                int64_t(noteBar) * pattern->length / noteBarCount)}));
        const auto sendPacket = [this](const auto& packet) { sendController(packet); };
        clipSync.pump(now, sendPacket);
        noteSync.pump(now, sendPacket);
    }

    void focusMixerTrack(int track, bool reveal) {
        mixerTrack = std::clamp(track, 0, 31);
        if (!viewArrangement) return;
        const auto& tracks = viewArrangement->tracks;
        for (size_t i = 0; i < strips.size(); ++i)
            strips[i]->setChannelSelected(tracks[i].id == mixerTrack);
        if (!reveal) return;
        const auto selected = std::find_if(tracks.begin(), tracks.end(),
            [track](const auto& item) { return item.id == track; });
        if (selected != tracks.end()) {
            const auto bounds = strips[size_t(selected - tracks.begin())]->getBounds();
            const auto visible = mixerViewport.getViewArea();
            if (!visible.contains(bounds.getCentreX(), 0))
                mixerViewport.setViewPosition(bounds.getX(), 0);
        }
    }

    void applyMpcMixerEdit(const opensampl_controller::MixerEdit& edit) {
        if (!viewArrangement || !viewArrangement->track(int(edit.track))) return;
        auto& track = engine.mixer[edit.track];
        using opensampl_controller::MixerAction;
        switch (edit.action) {
            case MixerAction::Level: track.trim.store(float(edit.value) / 63.5f); break;
            case MixerAction::Pan: track.balance.store(float(edit.value) / 63.5f - 1.f); break;
            case MixerAction::Mute: track.mute.store(!track.mute.load()); break;
            case MixerAction::Solo: track.solo.store(!track.solo.load()); break;
        }
        focusMixerTrack(int(edit.track), true);
        for (auto& strip : strips) strip->syncControls();
    }

    void updateButtons() {
        play.setEnabled(sessionReady);
        play.setButtonText(engine.playing.load() ? "Pause" : "Play");
        stop.setEnabled(sessionReady);
    }

    int activeNav() const {
        switch (view) {
            case View::Main: case View::SampleEditor: return 0;
            case View::Sequencer: case View::PianoRoll: case View::DrumGrid: return 1;
            case View::Arranger: return 2;
            case View::Mixer: return 3;
            case View::Fx: return 4;
            case View::Browser: return 5;
            case View::Settings: return 6;
        }
        return 0;
    }

    juce::Rectangle<int> contentArea() const {
        const int top = getHeight() * 49 / 240;
        return getLocalBounds().reduced(22, 0).withTrimmedTop(top).withTrimmedBottom(63);
    }

    const opensampl_playlist::Clip* selectedClip() const {
        return project ? project->playlist.find(selectedClipId) : nullptr;
    }

    const opensampl_playlist::Clip* clipAt(juce::Point<float> point) const {
        if (!project) return nullptr;
        for (auto hit = clipHits.rbegin(); hit != clipHits.rend(); ++hit)
            if (hit->second.contains(point)) return project->playlist.find(hit->first);
        return nullptr;
    }

    void seekTick(double tick) {
        if (!sessionReady) return;
        const auto frame = tick * engine.rate.load() * 60.0 /
            (project->tempo * opensampl_playlist::ticksPerBeat);
        send(Command::Seek, int64_t(std::clamp(frame, 0.0, double(INT64_MAX / 2))));
        grabKeyboardFocus();
    }

    void setView(View next) {
        if (view != next) selectPianoNote(std::nullopt);
        view = next;
        if (view == View::Mixer)
            if (const auto* clip = selectedClip()) focusMixerTrack(clip->track, true);
        noteGrid = {};
        laneWheelRemainder = barWheelRemainder = 0.f;
        const bool noteView = isNoteView();
        refreshNoteLaneScroll();
        rollButton.setVisible(noteView);
        gridButton.setVisible(noteView);
        previousBar.setVisible(noteView);
        nextBar.setVisible(noteView);
        refreshDevices.setVisible(next == View::Settings);
        audioOutput.setVisible(next == View::Settings);
        if (next == View::Settings) refreshAudioOutputs();
        bankButton.setVisible(next == View::Main);
        for (auto* child : std::array<juce::Component*,4>{&browser, &folder, &up, &openRow})
            child->setVisible(view == View::Browser);
        mixerViewport.setVisible(view == View::Mixer);
        const bool inspector = view == View::Main || view == View::Sequencer ||
            view == View::PianoRoll || view == View::DrumGrid || view == View::SampleEditor || view == View::Fx;
        clipChoice.setVisible(inspector && project.has_value());
        seekClip.setVisible(inspector && selectedClip() != nullptr);
        if (view == View::SampleEditor && !browserWave) loadSelectedWave();
        if (view == View::Main) inspectPad();
        menuItemsChanged();
        repaint();
    }

    void rebuildSessionViews() {
        clipsDirty = notesDirty = true;
        strips.clear();
        clipChoice.clear(juce::dontSendNotification);
        clipHits.clear();
        selectedClipId = 0;
        noteLaneStarts.fill(-1);
        waveform.clear();
        waveName.clear();
        browserWave = false;
        activeBank = selectedPad = 0;
        if (viewArrangement && project) {
            for (const auto& track : viewArrangement->tracks) {
                auto strip = std::make_unique<MixerStrip>(engine.mixer[size_t(track.id)],
                    juce::String::fromUTF8(track.name.c_str()), trackColour(*project, track.id));
                const int trackId = track.id;
                strip->onTouched = [this, trackId] { focusMixerTrack(trackId, false); };
                mixerContent.addAndMakeVisible(*strip);
                strips.push_back(std::move(strip));
            }
            int item = 0;
            for (const auto& clip : project->playlist.clips()) {
                const auto name = clip.kind == Kind::Audio
                    ? juce::String::fromUTF8(fs::path(clip.source).filename().string().c_str())
                    : "Seq " + juce::String(opensampl_playlist::sequenceIndex(clip.source) + 1);
                clipChoice.addItem("T" + juce::String(clip.track + 1) + "  " + name, ++item);
            }
            if (!project->playlist.clips().empty()) selectClip(project->playlist.clips().front(), false);
        }
        resized();
    }

    void selectClip(const opensampl_playlist::Clip& clip, bool refreshWave) {
        if (selectedClipId != clip.id) {
            selectPianoNote(std::nullopt);
            notesDirty = true;
            noteBar = 0;
            noteLaneStarts.fill(-1);
            laneWheelRemainder = barWheelRemainder = 0.f;
        }
        selectedClipId = clip.id;
        noteGrid = {};
        const int sequence = opensampl_playlist::sequenceIndex(clip.source);
        noteBarCount = clip.kind == Kind::Pattern && sequence >= 0
            ? std::max(1, sequenceBars[size_t(sequence)]) : 1;
        browserWave = false;
        const auto& clips = project->playlist.clips();
        const auto selected = std::find_if(clips.begin(), clips.end(),
            [&clip](const auto& candidate) { return candidate.id == clip.id; });
        clipChoice.setSelectedId(int(std::distance(clips.begin(), selected)) + 1,
                                 juce::dontSendNotification);
        refreshNoteLaneScroll();
        if (refreshWave && view == View::SampleEditor) loadSelectedWave();
        if (view == View::Main) inspectPad();
        repaint();
    }

    void loadSelectedWave() {
        waveform.clear();
        waveName.clear();
        const auto* clip = selectedClip();
        if (!clip || clip->kind != Kind::Audio) return;
        fs::path path(clip->source);
        if (!mediaRoots.empty() && resolves(clip->source, mediaRoots)) {
            const auto& [prefix, root] = *mediaRoots.begin();
            path = root / clip->source.substr(prefix.size());
        }
        readWave(juce::File(juce::String::fromUTF8(path.string().c_str())));
    }

    void readWave(const juce::File& file) {
        studio::AudioAsset data;
        waveform.clear();
        waveName = file.getFileName();
        if (!studio::loadWavAsset(file.getFullPathName().toStdString(), data, 48000u * 60u * 5u)) {
            status.setText("Could not decode " + waveName, juce::dontSendNotification);
            return;
        }
        waveSeconds = double(data.frames()) / data.sampleRate;
        waveform.resize(std::min<size_t>(1024, data.frames()));
        for (size_t i = 0; i < waveform.size(); ++i) {
            const auto begin = i * data.frames() / waveform.size();
            const auto end = (i + 1) * data.frames() / waveform.size();
            for (size_t f = begin; f < end; ++f)
                waveform[i] = std::max({waveform[i], std::abs(data.interleavedStereo[2*f]),
                                        std::abs(data.interleavedStereo[2*f+1])});
        }
    }

    void browse(const juce::File& directory) {
        if (!directory.isDirectory()) return;
        browserRoot = directory;
        browserFiles = directory.findChildFiles(juce::File::findDirectories | juce::File::ignoreHiddenFiles, false);
        browserFiles.addArray(directory.findChildFiles(juce::File::findFiles | juce::File::ignoreHiddenFiles,
                                                       false, "*.osampl;*.wav;*.WAV"));
        browserFiles.sort();
        browser.updateContent();
        browser.deselectAllRows();
        openRow.setEnabled(false);
        repaint();
    }

    void chooseFolder() {
        chooser = std::make_unique<juce::FileChooser>("Choose Media Folder", browserRoot);
        chooser->launchAsync(juce::FileBrowserComponent::openMode |
                             juce::FileBrowserComponent::canSelectDirectories,
            [this](const juce::FileChooser& selected) { browse(selected.getResult()); });
    }

    int getNumRows() override { return browserFiles.size(); }

    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override {
        if (!juce::isPositiveAndBelow(row, browserFiles.size())) return;
        if (selected) {
            g.fillAll(juce::Colour(0xff344957));
            g.setColour(juce::Colour(0xff6ab9d1));
            g.fillRect(0, 0, 3, height);
        }
        const auto& file = browserFiles.getReference(row);
        g.setColour(file.isDirectory() ? juce::Colour(0xffe6bb62) : juce::Colour(0xff8bbcc8));
        if (file.isDirectory()) {
            g.fillRect(13, height / 2 - 6, 8, 3);
            g.fillRoundedRectangle(11.f, float(height / 2 - 4), 19.f, 11.f, 1.f);
        } else {
            g.drawRect(14, height / 2 - 6, 12, 14, 1);
        }
        g.setColour(ink);
        g.setFont(juce::FontOptions(16.f));
        g.drawFittedText(file.getFileName(), 42, 0, width - 52, height,
                         juce::Justification::centredLeft, 1);
    }

    void selectedRowsChanged(int row) override {
        openRow.setEnabled(juce::isPositiveAndBelow(row, browserFiles.size()));
    }
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override { activateBrowserRow(row); }
    void returnKeyPressed(int row) override { activateBrowserRow(row); }

    void activateBrowserRow(int row) {
        if (!juce::isPositiveAndBelow(row, browserFiles.size())) return;
        const auto file = browserFiles.getReference(row);
        if (file.isDirectory()) browse(file);
        else if (file.hasFileExtension("osampl")) load(file);
        else if (file.hasFileExtension("wav")) {
            readWave(file);
            browserWave = true;
            setView(View::SampleEditor);
        }
    }

    const std::array<std::string,128>* currentKit() const {
        const auto* clip = selectedClip();
        if (!clip || clip->kind != Kind::Pattern) return nullptr;
        const auto it = kitPaths.find(opensampl_playlist::sequenceIndex(clip->source));
        return it == kitPaths.end() ? nullptr : &it->second;
    }

    void inspectPad() {
        waveform.clear();
        waveName.clear();
        if (const auto* clip = selectedClip(); clip && clip->kind == Kind::Audio) {
            loadSelectedWave();
        } else if (const auto* kit = currentKit(); kit && !(*kit)[size_t(selectedPad)].empty()) {
            const auto& source = (*kit)[size_t(selectedPad)];
            if (!mediaRoots.empty() && resolves(source, mediaRoots)) {
                const auto& [prefix, root] = *mediaRoots.begin();
                const auto path = root / source.substr(prefix.size());
                readWave(juce::File(juce::String::fromUTF8(path.string().c_str())));
            }
        }
        repaint();
    }

    void drawWaveform(juce::Graphics& g, juce::Rectangle<int> bounds) {
        const auto box = bounds.toFloat();
        gradient(g, box, juce::Colour(0xff151923), juce::Colour(0xff0a0c12), 6);
        g.setColour(red.darker());
        g.drawRoundedRectangle(box.reduced(0.5f), 6, 1.f);
        if (waveform.empty()) {
            g.setColour(muted);
            g.setFont(juce::FontOptions(20.f));
            g.drawText("NO SAMPLE LOADED", bounds, juce::Justification::centred);
            return;
        }
        auto display = bounds.reduced(12);
        const auto travel = float(display.getWidth()) / float(waveform.size());
        const auto mid = float(display.getCentreY());
        g.setColour(juce::Colour(0xff294d8f));
        g.drawHorizontalLine(int(mid), float(display.getX()), float(display.getRight()));
        for (size_t i = 0; i < waveform.size(); ++i) {
            const auto peak = std::min(1.f, waveform[i]);
            const auto half = peak * float(display.getHeight()) * 0.48f;
            const auto x = float(display.getX()) + travel * float(i);
            g.setColour(juce::Colour(0xff2769c9).interpolatedWith(juce::Colour(0xff8edc67), peak));
            g.drawVerticalLine(int(x), mid - half, mid + half);
        }
    }

    void paintMain(juce::Graphics& g, juce::Rectangle<int> area) {
        auto wave = area.removeFromTop(area.getHeight() * 5 / 9).reduced(1, 4);
        drawWaveform(g, wave);
        if (!waveName.isEmpty()) {
            g.setColour(ink);
            g.setFont(juce::FontOptions(13.f));
            g.drawFittedText(waveName, wave.reduced(12, 7).removeFromTop(19),
                             juce::Justification::centredLeft, 1);
        }

        const auto bottom = area.reduced(1, 3);
        gradient(g, bottom.toFloat(), juce::Colour(0xff161722), juce::Colour(0xff090a0e), 6);
        auto cells = bottom.reduced(11, 8);
        auto timing = cells.removeFromLeft(cells.getWidth() * 34 / 100);
        g.setColour(muted);
        g.setFont(juce::FontOptions(14.f));
        g.drawText("TIME SIGNATURE", timing.removeFromTop(21), juce::Justification::centredLeft);
        constexpr const char* meters[] = {"4/4","2/4","3/4","5/4","6/8","7/8","9/8","12/8","3/8"};
        g.setColour(ink);
        g.setFont(juce::FontOptions(32.f));
        g.drawText(project ? meters[project->meter] : "4/4", timing.removeFromTop(43),
                   juce::Justification::centredLeft);
        const int side = std::min(cells.getHeight() / 4, cells.getWidth() / 9);
        auto pads = cells.removeFromLeft(4 * side + 24).reduced(12, 0);
        const auto* kit = currentKit();
        for (size_t i = 0; i < padButtons.size(); ++i) {
            const int absolutePad = activeBank * 16 + int(i);
            auto pad = juce::Rectangle<int>{pads.getX() + int(i % 4) * side,
                pads.getY() + (3 - int(i / 4)) * side, side, side}.reduced(2);
            padButtons[i] = pad;
            const bool filled = kit && !(*kit)[size_t(absolutePad)].empty();
            g.setColour(absolutePad == selectedPad ? juce::Colour(0xff9e1731) : juce::Colour(0xff1b1822));
            g.fillRoundedRectangle(pad.toFloat(), 4);
            g.setColour(red.darker());
            g.drawRoundedRectangle(pad.toFloat().reduced(0.5f), 4, 1.f);
            if (filled) {
                g.setColour(juce::Colour(0xff6ab9d1));
                g.fillRect(pad.getRight() - 6, pad.getY() + 3, 3, 3);
            }
            g.setColour(filled || absolutePad == selectedPad ? ink : muted);
            g.setFont(juce::FontOptions(13.f, juce::Font::bold));
            g.drawText(juce::String(int(i) + 1), pad, juce::Justification::centred);
        }
        g.setFont(juce::FontOptions(14.f));
        g.setColour(muted);
        auto statusCells = cells.reduced(13, 0);
        const auto tick = sessionReady ? currentTick() : 0.;
        const auto ticks = project ? barTicks[project->meter] : barTicks[0];
        g.drawText("TRANSPORT", statusCells.removeFromTop(21), juce::Justification::centredLeft);
        g.setColour(ink);
        g.setFont(juce::FontOptions(21.f));
        g.drawText(juce::String(engine.playing.load() ? "PLAYING" : "STOPPED") + "  /  BAR " +
                   juce::String(int64_t(tick / ticks) + 1), statusCells.removeFromTop(38),
                   juce::Justification::centredLeft);
    }

    bool publishEdit(std::shared_ptr<studio::Arrangement> arrangement) {
        int64_t end = 0;
        for (const auto& clip : arrangement->clips.clips())
            end = std::max(end, clip.position + clip.length);
        if (!engine.updateArrangement(*arrangement, end)) {
            status.setText("Engine is busy. Try the edit again.", juce::dontSendNotification);
            return false;
        }
        viewArrangement = std::move(arrangement);
        sessionEnd = end;
        return true;
    }

    bool isNoteView() const {
        return view == View::Sequencer || view == View::PianoRoll || view == View::DrumGrid;
    }

    int defaultNoteLaneStart(const studio::Pattern& pattern, bool fromMpc = false) const {
        int highest = view == View::PianoRoll && (fromMpc || pattern.notes.empty()) ? 60 : 0;
        for (const auto& note : pattern.notes)
            highest = std::max(highest, view == View::PianoRoll ? note.pitch : note.sourcePad);
        return std::clamp(highest - 7, 0, 120);
    }

    int noteLaneStart() const {
        const int start = noteLaneStarts[size_t(view == View::PianoRoll)];
        if (start >= 0) return start;
        const auto* pattern = selectedPattern();
        return pattern ? defaultNoteLaneStart(*pattern) : 0;
    }

    void setNoteLaneStart(int start) {
        noteLaneStarts[size_t(view == View::PianoRoll)] = std::clamp(start, 0, 120);
        refreshNoteLaneScroll();
        repaint();
    }

    void refreshNoteLaneScroll() {
        const bool visible = isNoteView() && selectedPattern();
        noteLaneScroll.setVisible(visible);
        if (visible) {
            const int start = noteLaneStart();
            noteLaneScroll.setCurrentRangeStart(view == View::PianoRoll ? 120 - start : start,
                                                juce::dontSendNotification);
        }
    }

    void scrollBarMoved(juce::ScrollBar* bar, double position) override {
        if (bar != &noteLaneScroll || !isNoteView() || !selectedPattern()) return;
        const auto start = int(std::lround(position));
        setNoteLaneStart(view == View::PianoRoll ? 120 - start : start);
    }

    void scrollNoteBars(int steps) {
        const int next = std::clamp(noteBar + steps, 0, noteBarCount - 1);
        if (next == noteBar) return;
        noteBar = next;
        notesDirty = true;
        repaint();
    }

    std::optional<size_t> noteAt(juce::Point<float> point) const {
        if (!noteGrid.toFloat().contains(point) || noteHitModel != viewArrangement.get()) return {};
        for (auto hit = noteHits.rbegin(); hit != noteHits.rend(); ++hit)
            if (hit->second.contains(point)) return hit->first;
        return {};
    }

    const studio::Note* pickedNote() const {
        const auto* pattern = selectedPattern();
        if (!pattern || !pianoSelection || pianoSelectionModel.lock() != viewArrangement ||
            *pianoSelection >= pattern->notes.size()) return nullptr;
        return &pattern->notes[*pianoSelection];
    }

    void selectPianoNote(std::optional<size_t> index) {
        pianoSelection = index;
        pianoSelectionModel = viewArrangement;
        pianoGhost.reset();
        repaint();
    }

    void dragPianoNote(juce::Point<int> movement) {
        const auto* note = pickedNote();
        const auto* pattern = selectedPattern();
        if (!note || !pattern || noteGrid.isEmpty()) return;
        auto edited = *note;
        const auto span = pattern->length / std::max(1, noteBarCount);
        const auto ticks = int64_t(std::llround(double(movement.x) * span / noteGrid.getWidth()));
        const auto semitones = int(std::lround(-double(movement.y) * 8 / noteGrid.getHeight()));
        edited.start = std::clamp(note->start + ticks, int64_t(0), pattern->length - note->duration);
        edited.pitch = std::clamp(note->pitch + semitones, 0, 127);
        pianoGhost = edited;
        repaint();
    }

    void commitPianoNote(std::optional<studio::Note> replacement) {
        const auto* original = pickedNote();
        const auto* selected = selectedPattern();
        if (!original || !selected) return;
        if (replacement && (replacement->start == original->start && replacement->pitch == original->pitch)) {
            repaint();
            return;
        }
        auto model = std::make_shared<studio::Arrangement>(*viewArrangement);
        const auto pattern = std::find_if(model->patterns.begin(), model->patterns.end(),
            [&](const auto& value) { return value.id == selected->id; });
        if (pattern == model->patterns.end()) return;
        const auto index = *pianoSelection;
        if (replacement) {
            if (!studio::valid(*replacement, pattern->length)) return;
            pattern->notes[index] = *replacement;
        } else {
            pattern->notes.erase(pattern->notes.begin() + std::ptrdiff_t(index));
        }
        if (publishEdit(std::move(model))) {
            notesDirty = true;
            selectPianoNote(replacement ? std::optional<size_t>(index) : std::nullopt);
            status.setText(replacement ? "Note moved" : "Note deleted", juce::dontSendNotification);
        }
    }

    void editNote(juce::Point<int> point, bool createOnly = false) {
        if (!noteGrid.contains(point)) return;
        const int row = (point.y - noteGrid.getY()) * 8 / noteGrid.getHeight();
        const int step = (point.x - noteGrid.getX()) * 16 / noteGrid.getWidth();
        const bool pitched = view == View::PianoRoll;
        editNoteCell(noteLaneStart() + (pitched ? 7 - row : row), step, createOnly);
    }

    void editNoteCell(int lane, int step, bool createOnly = false) {
        const auto* selected = selectedPattern();
        if (!selected) return;
        auto model = std::make_shared<studio::Arrangement>(*viewArrangement);
        const auto pattern = std::find_if(model->patterns.begin(), model->patterns.end(),
            [&](const auto& value) { return value.id == selected->id; });
        if (pattern == model->patterns.end()) return;
        const auto barStart = int64_t(noteBar) * pattern->length / noteBarCount;
        const auto barEnd = int64_t(noteBar + 1) * pattern->length / noteBarCount;
        const auto duration = barEnd - barStart;
        if (duration < 16) return;
        const auto start = barStart + duration * step / 16;
        const auto end = barStart + duration * (step + 1) / 16;
        const bool pitched = view == View::PianoRoll;
        const auto previous = std::find_if(pattern->notes.begin(), pattern->notes.end(),
            [&](const auto& note) {
                return (pitched ? note.pitch : note.sourcePad) == lane &&
                    note.start >= start && note.start < end;
            });
        if (previous != pattern->notes.end() && createOnly) return;
        if (previous != pattern->notes.end()) pattern->notes.erase(previous);
        else {
            studio::Note note;
            note.start = start;
            note.duration = end - start;
            note.sourcePad = pitched
                ? std::clamp(lane - 48, 0, 15) + activeBank * 16 : lane;
            note.pitch = pitched ? lane : midi_grid::drum_key_for_pad(lane);
            if (!studio::valid(note, pattern->length)) return;
            pattern->notes.push_back(note);
        }
        if (publishEdit(std::move(model))) {
            notesDirty = true;
            status.setText("MIDI edited in session", juce::dontSendNotification);
        }
        repaint();
    }

    void refreshAudioOutputs() {
        audioOutputNames.clear();
        audioOutput.clear(juce::dontSendNotification);
        if (auto* type = device.getCurrentDeviceTypeObject()) {
            type->scanForDevices();
            audioOutputNames = type->getDeviceNames();
        }
        for (int i = 0; i < audioOutputNames.size(); ++i)
            audioOutput.addItem(audioOutputNames[i], i + 1);
        const auto current = device.getAudioDeviceSetup().outputDeviceName;
        audioOutput.setSelectedId(audioOutputNames.indexOf(current) + 1, juce::dontSendNotification);
        audioOutput.setEnabled(!audioOutputNames.isEmpty());
    }

    void selectAudioOutput() {
        const auto index = audioOutput.getSelectedId() - 1;
        if (!juce::isPositiveAndBelow(index, audioOutputNames.size())) return;
        const auto before = device.getAudioDeviceSetup();
        if (before.outputDeviceName == audioOutputNames[index]) return;
        const auto tick = sessionReady ? currentTick() : 0.0;
        const auto playing = engine.playing.load();
        auto setup = before;
        setup.outputDeviceName = audioOutputNames[index];
        setup.sampleRate = 0;
        setup.bufferSize = 0;
        setup.useDefaultOutputChannels = false;
        setup.outputChannels.clear();
        setup.outputChannels.setRange(0, 2, true);
        auto error = device.setAudioDeviceSetup(setup, true);
        if (error.isNotEmpty()) {
            const auto rollback = device.setAudioDeviceSetup(before, true);
            if (rollback.isNotEmpty()) error += " / " + rollback;
        }
        deviceError = device.getCurrentAudioDevice() ? juce::String{} : error;
        if (sessionReady && deviceError.isEmpty()) {
            seekTick(tick);
            if (playing) send(Command::Play);
        }
        status.setText(error.isEmpty() ? "Audio output: " + setup.outputDeviceName : error,
                       juce::dontSendNotification);
        refreshAudioOutputs();
        repaint();
    }

    void paintView(juce::Graphics& g) {
        auto area = contentArea();
        const auto line = [&](const juce::String& text, int height, juce::Colour colour, float size) {
            g.setFont(juce::FontOptions(size));
            g.setColour(colour);
            g.drawFittedText(text, area.removeFromTop(height).reduced(7, 0),
                             juce::Justification::centredLeft, 1);
        };
        if (view == View::Browser) {
            area.removeFromTop(35);
            line("STORAGE   /   " + browserRoot.getFileName()
                + "   /   " + juce::String(browserFiles.size()) + " items", 24, muted, 14);
            return;
        }
        if (view == View::Mixer) {
            line("MIXER", 26, ink, 19);
            if (strips.empty()) line("Open a project to mix its tracks.", 24, muted, 15);
            else line("VOLUME   /   PAN   /   MUTE   /   SOLO", 20, muted, 12);
            return;
        }

        if (view == View::Settings) {
            line("SETTINGS", 32, ink, 20);
            auto* output = device.getCurrentAudioDevice();
            line(output ? "AUDIO OUTPUT   /   " + output->getName() : "AUDIO OUTPUT   /   Unavailable",
                 34, ink, 16);
            if (output)
                line("SAMPLE RATE   /   " + juce::String(int(output->getCurrentSampleRate())) + " Hz",
                     33, muted, 15);
            line(mpcConnected ? "MPC SAMPLE   /   USB connected" : "MPC SAMPLE   /   Offline",
                 33, muted, 15);
            line("PLAYBACK DEVICE", 26, muted, 12);
            return;
        }
        if (project) area.removeFromTop(38);
        if (view == View::Main) {
            paintMain(g, area);
            return;
        }
        if (view == View::Fx) {
            line("INSERT EFFECTS   /   SAVED PROJECT", 32, ink, 19);
            const auto* clip = selectedClip();
            if (!clip || !juce::isPositiveAndBelow(clip->track, int(sourceInserts.size()))) {
                line("Select a track clip to see its inserts.", 28, muted, 15);
                return;
            }
            for (size_t i = 0; i < 4; ++i) {
                const auto type = sourceInserts[size_t(clip->track)][i];
                const auto& names = opensampl_fx::legacyArrangerNames;
                const auto label = juce::isPositiveAndBelow(type, int(names.size())) ? names[size_t(type)] : "Unknown";
                line("INSERT " + juce::String(i + 1) + "   /   " + label, 39, ink, 16);
            }
            return;
        }
        if (view == View::SampleEditor) {
            if (waveform.empty()) {
                line(waveName.isEmpty() ? "Select an audio clip or open a WAV in Browser."
                                        : "Waveform unavailable", 36, muted, 16);
                return;
            }
            line(waveName, 30, ink, 18);
            waveBounds = area.reduced(8, 8);
            drawWaveform(g, waveBounds);
            if (const auto* clip = selectedClip(); clip && !browserWave && sessionReady) {
                const double local = currentTick() - double(clip->position);
                const double source = opensampl_playlist::audioSourceTick(*clip, local);
                const double ratio = local >= 0 && local < double(clip->length) && source >= 0
                    ? source * 60.0 / (project->tempo * opensampl_playlist::ticksPerBeat * waveSeconds)
                    : -1.0;
                if (ratio >= 0.0 && ratio <= 1.0) {
                    g.setColour(gold);
                    g.drawVerticalLine(waveBounds.getX() + int(ratio * waveBounds.getWidth()),
                                       float(waveBounds.getY()), float(waveBounds.getBottom()));
                }
            }
            return;
        }
        if (!project) {
            line("Open a project or import a WAV.", 36, muted, 16);
            return;
        }
        const auto* clip = selectedClip();
        const auto* pattern = clip && clip->kind == Kind::Pattern && viewArrangement
            ? viewArrangement->pattern("pattern-" + std::to_string(opensampl_playlist::sequenceIndex(clip->source) + 1))
            : nullptr;
        if (!pattern) {
            line("Select a sequence clip.", 36, muted, 16);
            return;
        }
        const auto mode = view == View::PianoRoll ? "PIANO ROLL" :
                          view == View::DrumGrid ? "DRUM GRID" : "SEQUENCER";
        const auto bars = std::max(1, noteBarCount);
        const auto barStart = int64_t(noteBar) * pattern->length / bars;
        const auto barEnd = int64_t(noteBar + 1) * pattern->length / bars;
        const auto length = std::max<int64_t>(1, barEnd - barStart);
        line(juce::String(mode) + "   /   SEQ " + juce::String(opensampl_playlist::sequenceIndex(clip->source) + 1) +
             "   /   BAR " + juce::String(noteBar + 1) + " OF " + juce::String(bars), 29, ink, 16);
        const auto laneFor = [&](const studio::Note& note) {
            return view == View::PianoRoll ? note.pitch : std::max(0, note.sourcePad);
        };
        constexpr int rows = 8, steps = 16;
        const int low = noteLaneStart();
        const int high = low + rows - 1;
        auto grid = area.reduced(6).withTrimmedRight(14);
        const auto labels = grid.removeFromLeft(63);
        const auto row = float(grid.getHeight()) / rows;
        const auto column = float(grid.getWidth()) / steps;
        noteGrid = grid;
        noteHits.clear();
        noteHitModel = viewArrangement.get();

        const auto xAt = [&](double tick) {
            return float(grid.getX()) + float((tick - double(barStart)) / double(length) * grid.getWidth());
        };
        for (int i = 0; i < rows; ++i) {
            const auto y = float(grid.getY()) + i * row;
            const auto lane = view == View::PianoRoll ? high - i : low + i;
            const bool darkKey = view == View::PianoRoll &&
                (lane % 12 == 1 || lane % 12 == 3 || lane % 12 == 6 || lane % 12 == 8 || lane % 12 == 10);
            g.setColour(view == View::PianoRoll && !darkKey ? juce::Colour(0xffe0ddd6)
                                                          : juce::Colour(0xff2a2932));
            g.fillRoundedRectangle(float(labels.getX()), y + 1, float(labels.getWidth() - 3), row - 2, 3);
            g.setColour(view == View::PianoRoll && !darkKey ? surface : ink);
            g.setFont(juce::FontOptions(13.f));
            const auto label = view == View::PianoRoll
                ? juce::MidiMessage::getMidiNoteName(lane, true, true, 4)
                : "P" + juce::String(lane + 1);
            g.drawText(label, labels.getX() + 6, int(y), labels.getWidth() - 12, int(row),
                       juce::Justification::centredLeft);
            for (int step = 0; step < steps; ++step) {
                const juce::Rectangle<float> box(float(grid.getX()) + step * column + 1, y + 1,
                                                 column - 2, row - 2);
                g.setColour(step % 4 ? juce::Colour(0xff20222c) : juce::Colour(0xff2f2730));
                g.fillRoundedRectangle(box, 3);
                g.setColour(juce::Colour(0xff69323c));
                g.drawRoundedRectangle(box, 3, 0.8f);
            }
        }
        const auto* selectedNote = view == View::PianoRoll ? pickedNote() : nullptr;
        for (size_t index = 0; index < pattern->notes.size(); ++index) {
            const auto& original = pattern->notes[index];
            const bool selected = selectedNote == &original;
            const auto& note = selected && pianoGhost ? *pianoGhost : original;
            const auto lane = laneFor(note);
            if (lane < low || lane > high || note.start >= barEnd || note.start + note.duration <= barStart)
                continue;
            const auto laneRow = view == View::PianoRoll ? high - lane : lane - low;
            const auto start = std::max(barStart, note.start);
            const auto x = view == View::DrumGrid
                ? float(grid.getX()) + float((start - barStart) * steps / length) * column
                : xAt(double(start));
            const auto width = view == View::DrumGrid ? column
                : xAt(double(std::min(barEnd, note.start + note.duration))) - x;
            const auto y = float(grid.getY()) + laneRow * row;
            g.setColour(juce::Colour(0xfff26c48).interpolatedWith(juce::Colour(0xffffda79),
                                                               float(note.velocity) / 127.f));
            const juce::Rectangle<float> body{x + 2, y + 3.f, std::max(2.f, width - 4),
                                               std::max(1.f, row - 6.f)};
            g.fillRoundedRectangle(body, 3);
            if (view == View::PianoRoll) noteHits.emplace_back(index, body);
            if (selected) {
                g.setColour(juce::Colours::white);
                g.drawRoundedRectangle(body.reduced(0.5f), 3, 1.3f);
            }
        }

    }

    void choose(const juce::File& initial = {}) {
        chooser = std::make_unique<juce::FileChooser>("Open SamplOS Project", initial, "*.osampl");
        chooser->launchAsync(juce::FileBrowserComponent::openMode |
                             juce::FileBrowserComponent::canSelectFiles,
            [this](const juce::FileChooser& selected) {
                const auto file = selected.getResult();
                if (file.existsAsFile()) load(file);
            });
    }

    View view = View::Arranger;
    std::array<standalone_chrome::NavigationHit,7> tabs;
    juce::TextButton rollButton{"Piano Roll"}, gridButton{"Drum Grid"}, refreshDevices{"Reconnect audio"};
    juce::TextButton previousBar{"Prev"}, nextBar{"Next"};
    std::array<int,128> sequenceBars{};
    int noteBar = 0, noteBarCount = 1;
    juce::Rectangle<int> noteGrid;
    std::vector<std::pair<size_t, juce::Rectangle<float>>> noteHits;
    const studio::Arrangement* noteHitModel = nullptr;
    std::optional<size_t> pianoSelection;
    std::weak_ptr<const studio::Arrangement> pianoSelectionModel;
    std::optional<studio::Note> pianoGhost;
    std::array<int,2> noteLaneStarts{-1, -1};
    juce::ScrollBar noteLaneScroll{true};
    float laneWheelRemainder = 0.f, barWheelRemainder = 0.f;
    uint64_t draggedClip = 0;
    int64_t dragPosition = 0;
    juce::ComboBox audioOutput;
    juce::StringArray audioOutputNames;
    standalone_chrome::NavigationHit bankButton;
    std::map<int,std::array<std::string,128>> kitPaths;
    std::array<std::array<int,4>,33> sourceInserts{};
    std::array<juce::Rectangle<int>,16> padButtons;
    int activeBank = 0, selectedPad = 0;
    juce::ListBox browser;
    juce::TextButton folder{"Choose folder"}, up{"Up"}, openRow{"Open selected"};
    juce::File browserRoot;
    juce::Array<juce::File> browserFiles;
    juce::Component mixerContent;
    juce::Viewport mixerViewport;
    std::vector<std::unique_ptr<MixerStrip>> strips;
    juce::ComboBox clipChoice;
    juce::TextButton seekClip{"Go to clip start"};
    std::shared_ptr<const studio::Arrangement> viewArrangement;
    Roots mediaRoots;
    uint64_t selectedClipId = 0;
    std::vector<std::pair<uint64_t, juce::Rectangle<float>>> clipHits;
    std::vector<float> waveform;
    juce::String waveName;
    juce::Rectangle<int> waveBounds;
    double waveSeconds = 0.;
    bool browserWave = false;

    juce::TextButton open{"Open project"}, play{"Play"}, stop{"Stop"};
    juce::Label status;
    juce::String title{"No project open"};
    studio::Engine engine;
    juce::AudioDeviceManager device;
    juce::String deviceError;
    bool sessionReady = false;
    juce::Rectangle<int> rulerHitArea;
    double displayedEnd = 1.0;
    int64_t sessionEnd = 0;
    int connectionPoll = 0;
    int midiReceived = 0;
    bool mpcConnected = false, controllerArmed = false, reportedSnapshot = false;
    std::chrono::steady_clock::time_point nextMidiRetry{};
    std::atomic<int> pendingMidi{-1}, studioMidi{-1};
    std::atomic<bool> receivedReady{false}, receivedExit{false};
    std::atomic<int> requestedView{-1}, requestedStep{0}, requestedNote{-1};
    std::atomic<uint32_t> clipAck{0}, noteAck{0}, receivedClipMove{0}, receivedMixerEdit{0};
    std::atomic<int> receivedMixerTrack{-1}, receivedSelection{-1};
    std::atomic<uint32_t> receivedPlacement{0};
    int mixerTrack = 0;
    using ControllerOp = opensampl_controller::Op;
    studio::ControllerSync clipSync{ControllerOp::Begin, ControllerOp::Clip, ControllerOp::Commit};
    studio::ControllerSync noteSync{ControllerOp::NotesBegin, ControllerOp::Note, ControllerOp::NotesCommit};
    bool clipsDirty = true, notesDirty = true;
    bool studioPaired = false;
    std::chrono::steady_clock::time_point studioDeadline{};
    std::unique_ptr<juce::MidiOutput> controllerOutput;
    std::unique_ptr<juce::MidiInput> controller;
    std::unique_ptr<juce::FileChooser> chooser;
    std::optional<Project> project;
};

class Window : public juce::DocumentWindow {
public:
    explicit Window(const juce::String& commandLine)
        : DocumentWindow("SamplOS Studio", surface, allButtons) {
        auto studio = std::make_unique<Studio>();
        const auto path = commandLine.trim().unquoted();
        if (juce::File::isAbsolutePath(path)) studio->load(juce::File(path));
        setUsingNativeTitleBar(true);
        setContentOwned(studio.release(), true);
        setResizable(true, false);
        setResizeLimits(800, 520, 1920, 1200);
        centreWithSize(960, 720);
        setVisible(true);
    }
    Studio& studio() const { return *static_cast<Studio*>(getContentComponent()); }
    bool hasProject() const { return studio().hasProject(); }

    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
};

class DesktopApplication : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "SamplOS Studio"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    void initialise(const juce::String& commandLine) override {
        if (commandLine == "--smoke-mpc") {
            window = std::make_unique<Window>(juce::String{});
            juce::MessageManager::callAsync([this] {
                const bool ready = window->studio().smokeMpc();
                std::cout << (ready ? "MPC USB, SD Projects, and CoreMIDI input available\n"
                                    : "MPC connection smoke test failed\n");
                setApplicationReturnValue(ready ? 0 : 1);
                quit();
            });
            return;
        }
        const bool smokeProject = commandLine.startsWith("--smoke-project-audio ");
        const bool smokeAudio = smokeProject || commandLine.startsWith("--smoke-audio ");
        if (smokeAudio) {
            window = std::make_unique<Window>(juce::String{});
            const auto path = commandLine.fromFirstOccurrenceOf(" ", false, false).trim().unquoted();
            if (smokeProject) window->studio().load(juce::File(path));
            else window->studio().importAudio(juce::File(path));
            window->studio().beginSmokePlayback();
            juce::Timer::callAfterDelay(smokeProject ? 2000 : 600, [this] {
                const bool ready = window->studio().smokeAudioStarted();
                std::cout << (ready ? "CoreAudio rendered non-silent PCM and advanced the engine playhead\n"
                                    : "CoreAudio playback smoke test failed\n");
                setApplicationReturnValue(ready ? 0 : 1);
                quit();
            });
            return;
        }
        if (commandLine.startsWith("--smoke-session-edits ")) {
            const auto path = commandLine.fromFirstOccurrenceOf(" ", false, false);
            window = std::make_unique<Window>(path);
            juce::MessageManager::callAsync([this] {
                const bool ready = window->studio().smokeSessionEdits();
                std::cout << (ready ? "Live clip and MIDI edits updated the Studio session\n" :
                                      "Studio session-edit smoke test failed\n");
                setApplicationReturnValue(ready ? 0 : 1);
                quit();
            });
            return;
        }
        if (commandLine.startsWith("--smoke-views ")) {
            const auto path = commandLine.fromFirstOccurrenceOf(" ", false, false).trim().unquoted();
            window = std::make_unique<Window>(path);
            juce::MessageManager::callAsync([this, path] {
                const bool ready = window->studio().smokeViews(juce::File(path).withFileExtension(".wav"));
                std::cout << (ready ? "All ten views painted with real session data\n" :
                                      "Studio view smoke test failed\n");
                setApplicationReturnValue(ready ? 0 : 1);
                quit();
            });
            return;
        }
        const bool startController = commandLine.startsWith("--mpc-transport ");
        const bool smokeTest = commandLine.startsWith("--smoke-test ");
        const auto path = smokeTest || startController
            ? commandLine.fromFirstOccurrenceOf(" ", false, false) : commandLine;
        window = std::make_unique<Window>(path);
        if (startController)
            std::cout << (window->studio().enableMpcTransport() ? "MPC transport connected" :
                          "MPC transport unavailable") << std::endl;
        if (smokeTest) {
            juce::MessageManager::callAsync([this] {
                const bool ready = window->isShowing() && window->hasProject();
                std::cout << (ready ? "Window opened fixture\n"
                                    : "Window smoke test failed\n");
                setApplicationReturnValue(ready ? 0 : 1);
                quit();
            });
        }
    }
    void shutdown() override { window.reset(); }

private:
    std::unique_ptr<Window> window;
};
}

START_JUCE_APPLICATION(DesktopApplication)
