// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/mixer_fader.h"
#include <stdexcept>
#include <iostream>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    juce::ScopedJuceInitialiser_GUI gui;
    const auto root = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("samplos-pad-mixer", "");
    check(bool(root.createDirectory()), "create test card");
    struct RemoveTestCard {
        juce::File root;
        ~RemoveTestCard() { root.deleteRecursively(); }
    } cleanup{root};
    Session session;
    auto app = std::make_unique<OpenSamplApp>(nullptr, root);
    app->attach(session);
    const auto file = root.getChildFile("sample.wav");
    const std::vector<float> stereo(2048, .1f);
    check(OpenSamplApp::writeFloatWav(file, stereo.data(), stereo.size() / 2, 48000), "write test sample");
    for (unsigned pad = 0; pad < 128; pad += 16)
        check(app->assignFile(pad, file, false), "assign a sample in every bank");
    check(app->assignFile(127, file, false), "assign the final pad in bank H");

    const auto button = [&](SurfaceButton key, bool down) {
        const MidiEvent midi{uint8_t(down ? 0x90 : 0x80), surface_buttons[size_t(key)].number,
                            uint8_t(down ? 127 : 0)};
        app->surface({midi, surface_input(midi)});
    };
    const auto press = [&](SurfaceButton key) {
        button(key, true);
        button(key, false);
    };
    const auto control = [&](SurfaceControl key, int value) {
        const MidiEvent midi{0xb0, surface_controls[size_t(key)].number, uint8_t(value)};
        app->surface({midi, surface_input(midi)});
    };
    const auto turn = [&](int delta) { control(SurfaceControl::Wheel, (delta + 128) % 128); };
    const auto pad = [&](int index, bool down) {
        const MidiEvent midi{uint8_t(down ? 0x99 : 0x89), surface_pad_notes[size_t(index)],
                            uint8_t(down ? 100 : 0)};
        app->surface({midi, {}, index});
    };
    const auto focus = [&](int selected) {
        check(app->selectedPad.load() == selected && app->activeBank.load() == selected / 16,
              "physical bank must follow the selected absolute mixer channel");
    };

    button(SurfaceButton::Shift, true);
    press(SurfaceButton::WheelPush);
    button(SurfaceButton::Shift, false);
    check(app->page.load() == 3 && app->mixerTab.load() == 1, "enter full Pad Mixer");
    focus(0);
    turn(-1); focus(127); // A1 backwards to H16
    turn(1); focus(0);
    turn(15); focus(15);
    turn(1); focus(16); // A16 forwards to B1
    pad(0, true);
    check(app->held[16].load() && (app->trigger[16].load() & 255) == 100,
          "physical pads still audition their bank's sample from the mixer");
    press(SurfaceButton::PadBank); focus(32);
    pad(0, false);
    check(!app->held[16].load() && !app->held[32].load(), "release must follow the bank of the press");
    turn(-16); focus(16);

    const float originalGain = app->slots[0].gain.load();
    const float originalPan = app->slots[0].pan.load();
    for (int bank = 1; bank < 8; ++bank) {
        const size_t channel = size_t(bank * 16);
        focus(int(channel));
        control(SurfaceControl::K1, 72 + bank);
        control(SurfaceControl::K2, bank * 12);
        press(SurfaceButton::TopMiddle);
        press(SurfaceButton::TopRight);
        check(app->slots[channel].muted.load() && app->solo[channel].load(), "mute and solo affect selected bank");
        const auto kit = std::atomic_load(&app->playbackSoundKits[0]);
        check((*kit)[channel].gain == opensampl_fader::gain(float(72 + bank) / 127.f) &&
              (*kit)[channel].pan == (float(bank * 12) - 63.5f) / 63.5f && (*kit)[channel].muted,
              "gain, pan and mute publish to the absolute pad of the sequence kit");

        press(SurfaceButton::PadFx);
        check(app->mixerInserts.load(), "open inserts for the highlighted channel");
        button(SurfaceButton::Shift, true);
        turn(bank); // Choose a different built-in effect for each bank.
        button(SurfaceButton::Shift, false);
        check(app->insertType[channel][0].load() == bank && app->insertEnabled[channel][0].load(),
              "new insert is assigned to its own bank");
        press(SurfaceButton::WheelPush);
        check(app->insertDetail.load(), "open the selected bank's effect controls");
        control(SurfaceControl::Fader, 32 + bank);
        const auto inserts = std::atomic_load(&app->playbackInsertKits[0]);
        check((*inserts)[channel][0].enabled && (*inserts)[channel][0].type == bank &&
              (*inserts)[channel][0].amount == float(32 + bank) / 127.f,
              "effect parameter edits publish to the selected absolute pad");

        press(SurfaceButton::PadBank);
        const int next = ((bank + 1) % 8) * 16;
        focus(next);
        check(app->mixerInserts.load() && !app->insertDetail.load() && app->insertParameter.load() == 0,
              "changing banks during effect editing returns to the new pad's insert list");
        check(!app->insertEnabled[size_t(next)][0].load(), "the next bank retains its own empty chain");
        press(SurfaceButton::Minus); focus((next + 127) % 128);
        press(SurfaceButton::Plus); focus(next);
        press(SurfaceButton::TopLeft);
        check(!app->mixerInserts.load() && app->mixerTab.load() == 1, "B1 returns to the banked mixer");
    }

    focus(0);
    check(app->slots[0].gain.load() == originalGain && app->slots[0].pan.load() == originalPan &&
          !app->insertEnabled[0][0].load() && !app->slots[0].muted.load() && !app->solo[0].load(),
          "editing banks B-H must leave A1 unchanged");
    turn(-1); focus(127);
    control(SurfaceControl::Fader, 127);
    press(SurfaceButton::PadFx);
    turn(-1); // The eighth insert slot on the final pad in the kit.
    check(app->insertSlot.load() == 7, "all eight insert slots are accessible on H16");
    button(SurfaceButton::Shift, true);
    turn(1);
    button(SurfaceButton::Shift, false);
    check(app->insertEnabled[127][7].load() && app->insertType[127][7].load() == 1,
          "H16's eighth insert uses the final absolute pad");
    press(SurfaceButton::TopLeft);
    turn(1); focus(0);
    app->projectNameDraft = "Pad Mixer Banks";
    check(app->saveProject(), "save all bank edits");
    const auto project = app->projectCurrentFile;
    check(app->loadProjectFile(project), "reopen the saved pad mixer project");
    for (int bank = 1; bank < 8; ++bank) {
        const size_t channel = size_t(bank * 16);
        check(app->slots[channel].gain.load() == opensampl_fader::gain(float(72 + bank) / 127.f) &&
              app->slots[channel].pan.load() == (float(bank * 12) - 63.5f) / 63.5f &&
              app->slots[channel].muted.load() && app->solo[channel].load() &&
              app->insertEnabled[channel][0].load() && app->insertType[channel][0].load() == bank &&
              app->insertAmount[channel][0].load() == float(32 + bank) / 127.f,
              "the project round trip retains each bank's independent mixer and effect settings");
    }
    check(!app->insertEnabled[0][0].load() && !app->slots[0].muted.load() && !app->solo[0].load(),
          "A1 remains untouched after reopening the project");
    check(app->slots[127].gain.load() == 2.f && app->insertEnabled[127][7].load() &&
          app->insertType[127][7].load() == 1 && !app->insertEnabled[0][7].load(),
          "project round trip preserves H16 and its eighth insert slot");

    using namespace opensampl_fx;
    app->selectPadMixerPad(127);
    app->page.store(3);
    app->mixerInserts.store(true);
    app->insertDetail.store(false);
    app->insertSlot.store(7);
    button(SurfaceButton::Shift, true);
    turn(17); // Drive (1) to the first newly supported effect (18).
    check(app->insertType[127][7].load() == 18, "Pitch Correct is reachable on H16");
    for (int type = 18; type < padEffectCount; ++type) {
        check(app->insertType[127][7].load() == type, "every extended effect is selectable with the encoder");
        check(padArrangerEffect(type) > 0 && padParameterCount(type) == arrangerParameterCount(padArrangerEffect(type)),
              "extended effects expose their Arranger parameters");
        int instance = -1;
        AdvancedControls controls = defaultAdvancedControls(padArrangerEffect(type));
        if (type == 18) std::copy(opensampl_pitch::defaultControls.begin(), opensampl_pitch::defaultControls.end(), controls.begin());
        for (int sample = 0; sample < 512; ++sample) {
            float l = .2f * std::sin(float(sample) * .04f), r = l;
            check(app->extendedPadFx.process(instance, type, .75f, 1.f, controls, 48000.f, 120.f, 1,
                true, nullptr, l, r), "allocated and ran the actual shared processor");
            check(std::isfinite(l) && std::isfinite(r), "effect output stays finite");
        }
        app->extendedPadFx.release(instance);
        if (type + 1 < padEffectCount) turn(1);
    }
    turn(23 - (padEffectCount - 1)); // Multiband compressor: 12 editable parameters.
    button(SurfaceButton::Shift, false);
    press(SurfaceButton::WheelPush);
    turn(11);
    control(SurfaceControl::Fader, 81);
    check(app->eq6Params[127][7][9].load() == 81.f / 127.f, "parameter 12 uses the extended control storage");
    juce::Image editor(juce::Image::ARGB, 320, 240, true);
    juce::Graphics graphics(editor);
    app->draw(graphics);
    app->projectNameDraft = "Extended Pad FX";
    check(app->saveProject(), "save extended pad effect and controls");
    const auto extendedProject = app->projectCurrentFile;
    check(app->loadProjectFile(extendedProject), "load extended pad effect project");
    check(app->insertType[127][7].load() == 23 && app->eq6Params[127][7][9].load() == 81.f / 127.f,
          "extended insert ID and all parameters persist through save/load");
    check(app->insertType[0][7].load() == 0, "extended FX remain independent across banks");

    // Exercise the normal hardware pad trigger and complete live render path.
    check(app->resetEmptyProject(), "prepare an empty project for signal verification");
    check(app->assignFile(127, file, false), "assign H16 for audio verification");
    app->master.store(1.f);
    app->slots[127].gain.store(.2f);
    app->captureSoundKitPad(app->activePattern.load(), 127);
    app->page.store(0);
    app->selectPadMixerPad(127);
    const int utility = 27;
    check(padArrangerEffect(utility) == arrangerUtilityEffect, "utility mapping");
    app->insertType[127][0].store(utility);
    app->insertAmount[127][0].store(.75f);
    app->insertMix[127][0].store(1.f);
    app->eq6Params[127][0][2].store(.5f);
    const auto renderPad = [&](bool enabled) {
        app->insertEnabled[127][0].store(enabled);
        app->capturePadInserts(127);
        AudioBlock input {}, output {};
        pad(15, true);
        app->render(input, output);
        pad(15, false);
        double energy = 0;
        for (auto value : output) energy += std::abs(double(value));
        press(SurfaceButton::Stop);
        app->render(input, output);
        return energy;
    };
    AudioBlock initialInput {}, initialOutput {};
    app->render(initialInput, initialOutput); // acknowledge the reset before the first strike
    const double dry = renderPad(false), wet = renderPad(true);
    std::clog << "H16 dry=" << dry << " wet=" << wet << "\n";
    check(dry > 0 && wet > dry * 1.5, "H16 utility insert changes audible live signal");

}
