// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    Session session;
    auto app = std::make_unique<OpenSamplApp>();
    app->attach(session);
    app->audioWorkerStop.store(true);
    if (app->audioWorker.joinable()) app->audioWorker.join();
    app->master.store(1.f);
    app->bpm.store(120.f);
    app->sequenceTempo[0].store(90.f);
    app->sequenceBars[0].store(2);
    app->metronomeEnabled.store(false);
    app->countInEnabled.store(false);
    app->page.store(2);
    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->rate = audio_rate;
    sample->stereo.assign(audio_rate * 2, .08f);
    for (int sequence = 0; sequence < 2; ++sequence) {
        std::atomic_store(&app->slots[size_t(sequence)].sample, std::shared_ptr<const OpenSamplApp::Sample>(sample));
        app->captureSoundKit(sequence);
        app->midiEditor.add(sequence, midi_grid::drum_key_for_pad(sequence), 0, 16, 100, sequence);
        opensampl_playlist::Clip clip;
        clip.track = sequence;
        clip.source = std::to_string(sequence + 1);
        clip.length = clip.sourceLength = 8192;
        check(app->playlist.add(clip) != 0, "add pattern clips including a copy of the edited sequence");
    }
    app->publishMidi();
    opensampl_playlist::Clip audio;
    audio.kind = opensampl_playlist::Kind::Audio;
    audio.track = 2;
    audio.source = "test-audio.wav";
    audio.length = audio.sourceLength = 8192;
    const auto audioId = app->playlist.add(audio);
    check(audioId != 0, "add Arranger audio track");
    app->publishPlaylist();
    const auto pcm = std::make_shared<const std::vector<float>>(audio_rate * 2, .05f);
    OpenSamplApp::AudioWindow window;
    window.clipId = audioId;
    window.source = audio.source;
    window.sourceFrames = pcm->size() / 2;
    window.sampleRate = audio_rate;
    window.pcm = pcm;
    std::atomic_store(&app->audioWindows, std::make_shared<const std::vector<OpenSamplApp::AudioWindow>>(
        std::vector<OpenSamplApp::AudioWindow>{window}));

    const auto button = [&](SurfaceButton key, bool down) {
        const MidiEvent midi{uint8_t(down ? 0x90 : 0x80), surface_buttons[size_t(key)].number,
            uint8_t(down ? 127 : 0)};
        app->surface({midi, surface_input(midi)});
    };
    const auto press = [&](SurfaceButton key) { button(key, true); button(key, false); };
    const auto toggle = [&] { button(SurfaceButton::Shift, true); press(SurfaceButton::Play); button(SurfaceButton::Shift, false); };
    const auto voices = [&](int seq, int track) {
        return std::count_if(app->voices.begin(), app->voices.end(), [&](const auto& voice) {
            return voice.active && voice.soundSequence == seq && voice.arrangerTrack == track;
        });
    };
    AudioBlock input {}, output {};
    const auto advance = [&] { for (int i = 0; i < 4; ++i) app->render(input, output); };
    check(!app->sequenceArrangerMonitoring(), "sequence-only audition is the default");
    press(SurfaceButton::Play);
    advance();
    check(voices(0,-1) == 1 && voices(1,1) == 0, "solo grid plays the selected sequence alone");
    check(app->arrangerPeakL[2].load() == 0.f, "Arranger audio is silent in sequence-only mode");
    const int soloTick = app->midiTick.load();
    press(SurfaceButton::Stop); app->render(input, output);

    toggle();
    check(app->sequenceArrangerMonitoring() && !app->playing.load() && !app->playlistMode.load(),
        "SHIFT+PLAY changes audition mode without starting or changing recording context");
    press(SurfaceButton::Play);
    advance();
    check(voices(0,-1) == 1 && voices(0,0) == 0, "selected sequence plays once even if already placed in Arranger");
    check(voices(1,1) == 1 && app->arrangerPeakL[2].load() > 0.f,
        "combined mode plays other pattern clips and Arranger audio");
    check(app->midiTick.load() > soloTick, "combined playback uses the project tempo");
    const auto tick = app->midiTick.load();
    toggle();
    advance();
    check(app->playing.load() && app->midiTick.load() > tick && voices(0,-1) == 1 && voices(1,1) == 0,
        "switch back during playback without restarting the selected sequence");
    press(SurfaceButton::Stop); app->render(input, output);

    toggle();
    const auto clipCount = app->playlist.clips().size();
    press(SurfaceButton::SeqRecord);
    check(app->recording.load() && !app->playlistMode.load() && app->levelsRecordClipId.load() == 0 &&
        app->playlist.clips().size() == clipCount, "combined audition still records into the selected sequence only");
    press(SurfaceButton::Stop);
    app->render(input, output);

    app->page.store(7);
    app->playlistMode.store(true);
    const auto mutedPattern = app->playlist.clips()[1].id;
    auto overlapping = *app->playlist.find(mutedPattern);
    overlapping.source = "1";
    const auto otherPattern = app->playlist.add(overlapping);
    check(otherPattern, "add another pattern clip on the same track");
    app->publishPlaylist();
    app->playlistTrack.store(1);
    app->selectArrangerClip(mutedPattern);
    app->arrangerTrackMidi[1].store(opensampl_midi_link::TrackRoute::Both);
    press(SurfaceButton::Play);
    advance();
    check(voices(1, 1) == 1 && voices(0, 1) == 1, "both clips on the same track start sounding");
    auto& midiOut = app->arrangerMidiNotes[1];
    opensampl_midi_link::NoteMessage message;
    while (midiOut.peek(message)) midiOut.pop();

    press(SurfaceButton::Mute);
    advance();
    check(app->playlist.find(mutedPattern)->muted && !app->playlist.find(otherPattern)->muted &&
          !app->arrangerMuted[1].load(), "Mute toggles only the selected clip");
    check(voices(1, 1) == 0 && voices(0, 1) == 1, "retire only the muted clip's sounding voices");
    check(midiOut.peek(message) && message.note == midi_grid::drum_key_for_pad(1) && message.velocity == 0,
          "release the muted clip's MIDI note");
    midiOut.pop();
    check(!midiOut.peek(message), "leave the other clip's MIDI note held");

    app->playlistTrack.store(2);
    app->selectArrangerClip(audioId);
    press(SurfaceButton::Mute);
    app->arrangerPeakL[2].store(0.f);
    advance();
    check(app->playlist.find(audioId)->muted && app->arrangerPeakL[2].load() == 0.f,
          "selected audio clip stops contributing to the mix");
    press(SurfaceButton::Mute);
    advance();
    check(!app->playlist.find(audioId)->muted && app->arrangerPeakL[2].load() > 0.f,
          "unmute resumes audio at the current timeline position");

    press(SurfaceButton::Stop);
    app->render(input, output);
    press(SurfaceButton::Play);
    advance();
    check(voices(1, 1) == 0 && voices(0, 1) == 1, "a muted pattern does not retrigger on restart");
    press(SurfaceButton::Stop);
    app->render(input, output);

    button(SurfaceButton::Shift, true);
    press(SurfaceButton::Minus);
    button(SurfaceButton::Shift, false);
    check(app->playlist.find(audioId)->muted, "undo restores the preceding clip mute");
    app->selectArrangerClip(0);
    press(SurfaceButton::Mute);
    check(app->arrangerMuted[2].load() && app->playlist.find(audioId)->muted,
          "Mute with no selected clip still toggles the track");
}
