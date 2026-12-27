# The base and its bundled apps: every source under src/, at any depth up to
# src/a/b/. The build itself is in base.mk, which an app in its own
# repository includes too.
APP_SOURCES := $(wildcard src/*.cpp src/*/*.cpp src/*/*/*.cpp)
include base.mk

# The MPC binary carries its MP3 encoder and pitch FFT implementation.
LDLIBS += -Wl,-Bstatic -lmp3lame -Wl,-Bdynamic -lresolv

# The release builder statically links its HTTPS stack and embeds its CA roots.
# Native development builds may use the platform's libcurl instead.
ifdef SAMPLOS_CURL_PREFIX
build/obj/opensampl/plugin_http.o: CPPFLAGS += -I$(SAMPLOS_CURL_PREFIX)/include -Ibuild -DSAMPLOS_BUNDLED_CA
build/obj/opensampl/plugin_http.o: build/samplos-curl-ca.h
build/samplos-curl-ca.h: /etc/ssl/certs/ca-certificates.crt
	@mkdir -p $(@D)
	python3 -c 'import json, sys; from pathlib import Path; Path(sys.argv[2]).write_text("static constexpr char samplosCaBundle[] = " + json.dumps(Path(sys.argv[1]).read_text()) + ";\n")' $< $@
LDLIBS += $(SAMPLOS_CURL_PREFIX)/lib/libcurl.a -Wl,-Bstatic -lssl -lcrypto -Wl,-Bdynamic
else
build/obj/opensampl/plugin_http.o: CPPFLAGS += $(shell pkg-config --cflags libcurl)
LDLIBS += $(shell pkg-config --libs libcurl)
endif


# Compile the manual and screen captures into the application for offline help.
MANUAL_SOURCE := docs/OPENSAMPL-MANUAL.md
MANUAL_IMAGES := $(wildcard docs/manual-images/*.png)
build/opensampl-manual.h: $(MANUAL_SOURCE) $(MANUAL_IMAGES) tools/build_manual.py
	python3 tools/build_manual.py $(MANUAL_SOURCE) $@
build/obj/opensampl/opensampl_manual.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_manual.o: build/opensampl-manual.h

# Compile the curated catalog into immutable lookup tables for real-time playback.
build/opensampl-harmony-data.h: data/opensampl-harmony.json tools/build_harmony.py
	python3 tools/build_harmony.py $< $@
build/obj/opensampl/opensampl_audio.o build/obj/opensampl/opensampl_surface_global.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_audio.o build/obj/opensampl/opensampl_surface_global.o: build/opensampl-harmony-data.h
build/obj/opensampl/opensampl_page_levels.o build/obj/opensampl/opensampl_page_mixer.o build/obj/opensampl/opensampl_app.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_page_levels.o build/obj/opensampl/opensampl_page_mixer.o build/obj/opensampl/opensampl_app.o: build/opensampl-harmony-data.h
build/obj/opensampl/opensampl_page_mixer.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_page_mixer.o: build/rotary-cabinet-art.h build/rotary-backplate-art.h
build/obj/opensampl/opensampl_audio_levels.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_audio_levels.o: build/opensampl-harmony-data.h
build/obj/opensampl/opensampl_generate.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_generate.o: build/opensampl-harmony-data.h
build/obj/opensampl/opensampl_project_load.o build/obj/opensampl/opensampl_project_save.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_project_load.o build/obj/opensampl/opensampl_project_save.o: build/opensampl-harmony-data.h

build/vigobeatz-logo.h: docs/images/vigobeatz-logo.jpg
	@mkdir -p $(@D)
	python3 -c 'import sys; from pathlib import Path; data = Path(sys.argv[1]).read_bytes(); rows = (",".join(str(byte) for byte in data[i:i+24]) for i in range(0,len(data),24)); Path(sys.argv[2]).write_text("static constexpr unsigned char vigoBeatzLogo[] = {\n" + ",\n".join(rows) + "\n};\n")' $< $@
build/obj/opensampl/opensampl_about.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_about.o: build/vigobeatz-logo.h

build/mother-ducky-art.h: docs/images/mother-ducky-mascot.png
	@mkdir -p $(@D)
	python3 -c 'from pathlib import Path; import sys; data = Path(sys.argv[1]).read_bytes(); rows = (",".join(str(byte) for byte in data[i:i+24]) for i in range(0,len(data),24)); Path(sys.argv[2]).write_text("static constexpr unsigned char motherDuckyArt[] = {\n" + ",\n".join(rows) + "\n};\n")' $< $@
build/obj/opensampl/opensampl_arranger_routing.o: CPPFLAGS += -Ibuild
build/obj/opensampl/opensampl_arranger_routing.o: build/mother-ducky-art.h

build/amp-cabinets-art.h: docs/images/amp-cabinets.jpg
	@mkdir -p $(@D)
	python3 -c 'from pathlib import Path; import sys; data = Path(sys.argv[1]).read_bytes(); rows = (",".join(str(byte) for byte in data[i:i+24]) for i in range(0,len(data),24)); Path(sys.argv[2]).write_text("static constexpr unsigned char ampCabinetsArt[] = {\n" + ",\n".join(rows) + "\n};\n")' $< $@
build/obj/opensampl/analog_insert_panel.o: build/amp-cabinets-art.h
build/rotary-cabinet-art.h: docs/images/rotary-cabinet.jpg
	@mkdir -p $(@D)
	python3 -c 'from pathlib import Path; import sys; data = Path(sys.argv[1]).read_bytes(); rows = (",".join(str(byte) for byte in data[i:i+24]) for i in range(0,len(data),24)); Path(sys.argv[2]).write_text("static constexpr unsigned char rotaryCabinetArt[] = {\n" + ",\n".join(rows) + "\n};\n")' $< $@
build/rotary-backplate-art.h: docs/images/rotary-backplate.jpg
	@mkdir -p $(@D)
	python3 -c 'from pathlib import Path; import sys; data = Path(sys.argv[1]).read_bytes(); rows = (",".join(str(byte) for byte in data[i:i+24]) for i in range(0,len(data),24)); Path(sys.argv[2]).write_text("static constexpr unsigned char rotaryBackplateArt[] = {\n" + ",\n".join(rows) + "\n};\n")' $< $@

# Runs the external effect host against the SDK Stereo Delay fixture.
build/obj/tests/mpc_effect_smoke.o: tests/mpc_effect_smoke.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@

build/mpc-effect-smoke: build/obj/tests/mpc_effect_smoke.o build/obj/opensampl/external_knob_fx.o $(filter build/obj/juce_%,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

# Checks release installation without loading third-party DSP.
build/obj/tests/mpc_plugin_install_smoke.o: tests/mpc_plugin_install_smoke.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@

build/mpc-plugin-install-smoke: build/obj/tests/mpc_plugin_install_smoke.o build/obj/opensampl/opensampl_plugin_transfer.o build/obj/opensampl/plugin_http.o build/obj/opensampl/usb_internet.o $(filter build/obj/juce_core%,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

# Checks the DHCP wire format and direct Sample Mods HTTPS client.
build/obj/tests/mpc_plugin_network_smoke.o: tests/mpc_plugin_network_smoke.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@

build/mpc-plugin-network-smoke: build/obj/tests/mpc_plugin_network_smoke.o build/obj/opensampl/plugin_catalog.o build/obj/opensampl/plugin_http.o build/obj/opensampl/usb_internet.o $(filter build/obj/juce_core%,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

# Verifies the Sample Mods thumbnail and full-image preview path.
build/obj/tests/mpc_plugin_artwork_smoke.o: tests/mpc_plugin_artwork_smoke.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@

build/mpc-plugin-artwork-smoke: build/obj/tests/mpc_plugin_artwork_smoke.o build/obj/opensampl/plugin_artwork.o build/obj/opensampl/plugin_http.o build/obj/opensampl/usb_internet.o $(filter build/obj/juce_%,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

# Exercises the original App against an SD directory supplied by the host.
build/obj/desktop/native-session-smoke.o: desktop/native/native-session-smoke.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@

build/native-session-smoke: build/obj/desktop/native-session-smoke.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/desktop/native-session-smoke.d

# Exercises chop workspace transitions and recorded pitch through surface events.
build/obj/tests/chop_workspace_navigation.o: tests/chop_workspace_navigation.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/chop-workspace-navigation: build/obj/tests/chop_workspace_navigation.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/chop_workspace_navigation.d

build/obj/tests/pad_playback_lights.o: tests/pad_playback_lights.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/pad-playback-lights: build/obj/tests/pad_playback_lights.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/pad_playback_lights.d

build/obj/tests/pad_mixer_banks.o: tests/pad_mixer_banks.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/pad-mixer-banks: build/obj/tests/pad_mixer_banks.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/pad_mixer_banks.d

build/obj/tests/song_sequence_handoff.o: tests/song_sequence_handoff.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/song-sequence-handoff: build/obj/tests/song_sequence_handoff.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/song_sequence_handoff.d

build/obj/tests/piano_pad_view.o: tests/piano_pad_view.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/piano-pad-view: build/obj/tests/piano_pad_view.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/piano_pad_view.d

build/obj/tests/pad_onset.o: tests/pad_onset.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/pad-onset: build/obj/tests/pad_onset.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/pad_onset.d

build/obj/tests/sample_edit_controls.o: tests/sample_edit_controls.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/sample-edit-controls: build/obj/tests/sample_edit_controls.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/sample_edit_controls.d

build/obj/tests/record_quantize_triplets.o: tests/record_quantize_triplets.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/record-quantize-triplets: build/obj/tests/record_quantize_triplets.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/record_quantize_triplets.d

build/obj/tests/external_midi_recording.o: tests/external_midi_recording.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/external-midi-recording: build/obj/tests/external_midi_recording.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/external_midi_recording.d

build/obj/tests/midi_sync_output.o: tests/midi_sync_output.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/midi-sync-output: build/obj/tests/midi_sync_output.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/midi_sync_output.d

build/obj/tests/levels_ratchet_recording.o: tests/levels_ratchet_recording.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/levels-ratchet-recording: build/obj/tests/levels_ratchet_recording.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/levels_ratchet_recording.d

build/obj/tests/arranger_automation_copy.o: tests/arranger_automation_copy.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/arranger-automation-copy: build/obj/tests/arranger_automation_copy.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/arranger_automation_copy.d

# Exercises the audio callback, SD writer and WAV finalization as one take.
build/obj/tests/arranger_audio_recording.o: tests/arranger_audio_recording.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/arranger-audio-recording: build/obj/tests/arranger_audio_recording.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/arranger_audio_recording.d

# Reference artwork supplied for the SamplOS effect rack.
build/samplos-fx-faceplates.h: docs/images/samplos-fx-faceplates.png
	@mkdir -p $(@D)
	python3 -c 'import sys; from pathlib import Path; data = Path(sys.argv[1]).read_bytes(); rows = (",".join(str(byte) for byte in data[i:i+32]) for i in range(0,len(data),32)); Path(sys.argv[2]).write_text("static constexpr unsigned char samplosFxFaceplates[] = {\n" + ",\n".join(rows) + "\n};\n")' $< $@
build/obj/opensampl/analog_insert_panel.o: CPPFLAGS += -Ibuild
build/obj/opensampl/analog_insert_panel.o: build/samplos-fx-faceplates.h

# Exercises on-card expansion catalog persistence and invalidation.
build/obj/tests/expansion_index.o: tests/expansion_index.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/expansion-index: build/obj/tests/expansion_index.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/expansion_index.d

# Exercises keyword search with the persistent SD sample catalog.
build/obj/tests/sample_browser_index.o: tests/sample_browser_index.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/sample-browser-index: build/obj/tests/sample_browser_index.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/sample_browser_index.d

# Exercises the Sequence editor audition switch with both pattern and audio clips.
build/obj/tests/sequence_arranger_monitor.o: tests/sequence_arranger_monitor.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/sequence-arranger-monitor: build/obj/tests/sequence_arranger_monitor.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/sequence_arranger_monitor.d

# Exercises recording the initial Knob FX value and exploding drum clips into folders.
build/obj/tests/arranger_performance_edits.o: tests/arranger_performance_edits.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/arranger-performance-edits: build/obj/tests/arranger_performance_edits.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/arranger_performance_edits.d

# Exercises live multi-pad chopping, pad lights, review selection and per-pad WAVs.
build/obj/tests/live_chop_recording.o: tests/live_chop_recording.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -fno-access-control -c $< -o $@

build/live-chop-recording: build/obj/tests/live_chop_recording.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@

-include build/obj/tests/live_chop_recording.d
