// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/triad3_engine.h"
#include "opensampl/factory_sound_design.h"
#include <string>
#include "opensampl/xland_preset_names.h"
#include "opensampl/xland_voice.h"
#include <initializer_list>
#include <string_view>
#include <utility>

namespace opensampl_instruments {
enum class Instrument : int { SampleKit, Triad3, PhaseFM, Trappezoid, TrappezoidFM, XLand, Morph, BrassLabMini, Windpipe, Cathedral, RoomKeys, External };
inline constexpr std::array<const char*, 11> names {{"Sample Kit", "Triad-3", "Phase FM", "Trappezoid", "Trappezoid FM", "XLand!", "Morph", "BrassLabMini", "Windpipe", "Cathedral", "Room Keys"}};
inline constexpr std::array<const char*, 5> originalPresets {{"Amber Lead", "Sub Circuit", "Glass Keys", "Slow Orbit", "Pulse Wire"}};
inline constexpr std::array<const char*, 36> parameters {{
    "OSC 1 WAVE", "OSC 1 LEVEL", "OSC 1 OCTAVE", "OSC 1 DETUNE", "OSC 1 WIDTH",
    "OSC 2 WAVE", "OSC 2 LEVEL", "OSC 2 OCTAVE", "OSC 2 DETUNE", "OSC 2 WIDTH",
    "OSC 3 WAVE", "OSC 3 LEVEL", "OSC 3 OCTAVE", "OSC 3 DETUNE", "OSC 3 WIDTH",
    "AMP ATTACK", "AMP DECAY", "AMP SUSTAIN", "AMP RELEASE",
    "CUTOFF", "RESONANCE", "ENV AMOUNT", "FILTER ATTACK", "FILTER DECAY", "FILTER SUSTAIN", "FILTER RELEASE",
    "LFO 1 WAVE", "PITCH RATE", "PITCH DEPTH",
    "LFO 2 WAVE", "FILTER RATE", "FILTER DEPTH",
    "LFO 3 WAVE", "AMP RATE", "AMP DEPTH", "OUTPUT"
}};
inline constexpr std::array<const char*, 5> fmPresets {{"Velvet EP", "FM Sub", "Chrome Bell", "Orbit Pad", "Edge Bass"}};
inline constexpr std::array<const char*, 15> fmOperators {{
    "ALGORITHM", "CARRIER LEVEL", "CARRIER OCTAVE", "CARRIER DETUNE", "VELOCITY DEPTH",
    "MOD A RATIO", "MOD A INDEX", "MOD A DETUNE", "MOD A ENV", "MOD A FEEDBACK",
    "MOD B RATIO", "MOD B INDEX", "MOD B DETUNE", "MOD B ENV", "MOD B FEEDBACK"
}};
using Controls = std::array<float, parameters.size()>;

inline int waveIndex(float value) { return std::clamp(int(value * 4.f), 0, 3); }
inline int octave(float value) { return std::clamp(int(value * 5.f), 0, 4) - 2; }
inline float rate(float value) { return .08f + 14.f * value * value; }
inline float cutoff(float value) { return 40.f * std::pow(250.f, value); }
inline float time(float value) { return .003f + value * value * 3.f; }
// These entries are appended to the original bank so saved preset indices retain their names.
struct TriadFactoryPreset {
    const char* name;
    const char* category;
    std::array<float,5> osc1, osc2, osc3;
    std::array<float,4> amp;
    std::array<float,7> filter;
    std::array<float,3> pitchLfo, filterLfo, ampLfo;
    float output;
};
inline constexpr float sine = .125f, triangle = .375f, saw = .625f, pulse = .875f;
inline constexpr float sameOctave = .5f, octaveDown = .3f, octaveUp = .7f;
inline constexpr std::array<float,3> noLfo {{sine, 0.f, 0.f}};
inline constexpr std::array<float,5> silentOsc {{sine, 0.f, sameOctave, .5f, .5f}};
inline constexpr TriadFactoryPreset triadFactoryBank[] {
    // Each oscillator takes wave, level, octave, detune and pulse width.
    // The filter takes cutoff, resonance, envelope amount and ADSR.
    {"Deep Current", "Bass",
     {sine,.95f,octaveDown,.5f,.5f}, {triangle,.36f,sameOctave,.5f,.5f}, silentOsc,
     {.04f,.29f,.86f,.16f}, {.48f,.03f,.53f,.03f,.20f,.65f,.15f}, noLfo,noLfo,noLfo,.74f},
    {"Rubber Acid", "Bass",
     {saw,.85f,octaveDown,.5f,.5f}, {pulse,.22f,octaveDown,.5f,.32f}, silentOsc,
     {.03f,.24f,.45f,.13f}, {.49f,.62f,.83f,.02f,.23f,.12f,.21f}, noLfo,noLfo,noLfo,.55f},
    {"Pocket Square", "Bass",
     {pulse,.62f,octaveDown,.5f,.36f}, {sine,.58f,octaveDown,.5f,.5f}, {triangle,.29f,sameOctave,.50f,.5f},
     {.08f,.27f,.77f,.15f}, {.52f,.14f,.58f,.01f,.24f,.3f,.18f}, noLfo,noLfo,noLfo,.59f},
    {"Short Fuse", "Bass",
     {triangle,.83f,octaveDown,.5f,.5f}, {saw,.42f,sameOctave,.43f,.5f}, {pulse,.20f,sameOctave,.56f,.22f},
     {.035f,.19f,.28f,.14f}, {.48f,.18f,.86f,.02f,.19f,.09f,.14f}, noLfo,noLfo,noLfo,.55f},
    {"Moving Ground", "Bass",
     {sine,.68f,octaveDown,.50f,.5f}, {saw,.51f,octaveDown,.54f,.5f}, {pulse,.31f,sameOctave,.46f,.43f},
     {.06f,.28f,.79f,.20f}, {.55f,.35f,.57f,.03f,.24f,.55f,.21f}, noLfo,{triangle,.46f,.53f},noLfo,.51f},
    {"Soft Voltage", "Bass",
     {triangle,.89f,sameOctave,.5f,.5f}, {sine,.32f,octaveDown,.5f,.5f}, silentOsc,
     {.14f,.24f,.78f,.22f}, {.42f,.06f,.47f,.06f,.2f,.50f,.21f}, noLfo,noLfo,noLfo,.73f},

    {"Neon Unison", "Lead",
     {saw,.66f,sameOctave,.40f,.5f}, {saw,.61f,sameOctave,.60f,.5f}, {saw,.26f,octaveUp,.53f,.5f},
     {.065f,.28f,.76f,.25f}, {.83f,.16f,.56f,.04f,.30f,.45f,.23f}, {sine,.56f,.035f},noLfo,noLfo,.45f},
    {"Paper Reed", "Lead",
     {pulse,.80f,sameOctave,.50f,.20f}, {triangle,.43f,octaveUp,.47f,.5f}, silentOsc,
     {.16f,.34f,.69f,.22f}, {.70f,.32f,.58f,.11f,.33f,.49f,.19f}, {sine,.63f,.070f},noLfo,noLfo,.59f},
    {"Laser Ribbon", "Lead",
     {saw,.79f,sameOctave,.51f,.5f}, {pulse,.39f,sameOctave,.47f,.31f}, {triangle,.24f,octaveUp,.57f,.5f},
     {.04f,.23f,.78f,.29f}, {.68f,.34f,.69f,.12f,.24f,.32f,.28f}, {triangle,.72f,.09f},noLfo,noLfo,.48f},
    {"Night Whistle", "Lead",
     {sine,.92f,octaveUp,.5f,.5f}, {triangle,.31f,sameOctave,.48f,.5f}, silentOsc,
     {.14f,.36f,.74f,.27f}, {.81f,.09f,.50f,.09f,.35f,.53f,.29f}, {sine,.54f,.12f},noLfo,noLfo,.70f},
    {"Burnished Brass", "Lead",
     {saw,.68f,sameOctave,.48f,.5f}, {saw,.48f,sameOctave,.54f,.5f}, {pulse,.22f,octaveDown,.5f,.49f},
     {.11f,.28f,.67f,.23f}, {.62f,.23f,.77f,.15f,.26f,.41f,.24f}, noLfo,noLfo,noLfo,.51f},
    {"Arcade Relay", "Lead",
     {pulse,.76f,sameOctave,.5f,.44f}, {pulse,.31f,octaveUp,.5f,.15f}, {triangle,.25f,octaveDown,.5f,.5f},
     {.025f,.19f,.76f,.12f}, {.86f,.05f,.52f,.02f,.18f,.59f,.12f}, noLfo,noLfo,{pulse,.72f,.45f},.52f},

    {"Marble EP", "Keys",
     {sine,.82f,sameOctave,.5f,.5f}, {triangle,.32f,octaveUp,.50f,.5f}, {sine,.16f,.9f,.55f,.5f},
     {.035f,.45f,.30f,.30f}, {.78f,.08f,.65f,.02f,.24f,.12f,.24f}, noLfo,noLfo,{sine,.48f,.10f},.66f},
    {"Tin Toy", "Keys",
     {triangle,.63f,sameOctave,.5f,.5f}, {pulse,.23f,octaveUp,.5f,.27f}, {sine,.38f,.9f,.45f,.5f},
     {.028f,.32f,.16f,.27f}, {.83f,.19f,.56f,.02f,.23f,.14f,.21f}, noLfo,noLfo,noLfo,.61f},
    {"Drawbar Dust", "Keys",
     {sine,.85f,sameOctave,.5f,.5f}, {sine,.48f,octaveUp,.5f,.5f}, {triangle,.21f,.9f,.5f,.5f},
     {.06f,.16f,.96f,.14f}, {.81f,.02f,.50f,.03f,.23f,.6f,.15f}, {sine,.64f,.015f},noLfo,{sine,.54f,.20f},.63f},
    {"Velvet Chord", "Keys",
     {triangle,.68f,sameOctave,.46f,.5f}, {pulse,.29f,sameOctave,.54f,.25f}, {sine,.38f,octaveDown,.5f,.5f},
     {.09f,.36f,.57f,.27f}, {.58f,.16f,.68f,.07f,.29f,.35f,.27f}, noLfo,noLfo,noLfo,.66f},
    {"Pixel Clav", "Keys",
     {pulse,.71f,sameOctave,.50f,.24f}, {saw,.28f,octaveUp,.49f,.5f}, silentOsc,
     {.025f,.27f,.38f,.14f}, {.70f,.41f,.67f,.02f,.18f,.19f,.13f}, noLfo,noLfo,noLfo,.61f},
    {"Hollow Pipes", "Keys",
     {pulse,.57f,sameOctave,.49f,.51f}, {sine,.38f,octaveUp,.51f,.5f}, {sine,.25f,octaveDown,.5f,.5f},
     {.14f,.31f,.84f,.25f}, {.62f,.22f,.57f,.12f,.42f,.47f,.26f}, {sine,.56f,.065f},noLfo,noLfo,.62f},

    {"Wide Horizon", "Pad",
     {saw,.60f,sameOctave,.31f,.5f}, {saw,.55f,sameOctave,.70f,.5f}, {triangle,.30f,octaveDown,.51f,.5f},
     {.46f,.50f,.76f,.64f}, {.56f,.24f,.67f,.45f,.51f,.63f,.58f}, noLfo,{sine,.16f,.17f},noLfo,.46f},
    {"Warm Film", "Pad",
     {triangle,.59f,sameOctave,.44f,.5f}, {pulse,.35f,sameOctave,.56f,.32f}, {sine,.39f,octaveDown,.5f,.5f},
     {.52f,.56f,.77f,.57f}, {.55f,.17f,.55f,.52f,.49f,.65f,.58f}, {sine,.22f,.055f},{sine,.18f,.21f},noLfo,.59f},
    {"Ice Canopy", "Pad",
     {sine,.71f,sameOctave,.46f,.5f}, {triangle,.42f,octaveUp,.57f,.5f}, {pulse,.14f,.9f,.39f,.16f},
     {.53f,.53f,.68f,.73f}, {.78f,.14f,.63f,.57f,.51f,.60f,.59f}, noLfo,{triangle,.15f,.21f},{sine,.23f,.24f},.60f},
    {"Dusk Strings", "Pad",
     {saw,.60f,sameOctave,.45f,.5f}, {saw,.41f,octaveUp,.55f,.5f}, {triangle,.38f,sameOctave,.63f,.5f},
     {.42f,.31f,.82f,.51f}, {.64f,.13f,.59f,.35f,.44f,.54f,.48f}, {sine,.54f,.064f},noLfo,noLfo,.47f},
    {"Amber Choir", "Pad",
     {pulse,.42f,sameOctave,.55f,.23f}, {triangle,.62f,sameOctave,.37f,.5f}, {sine,.31f,octaveUp,.46f,.5f},
     {.52f,.50f,.75f,.66f}, {.69f,.43f,.62f,.41f,.48f,.51f,.65f}, {sine,.38f,.065f},{sine,.32f,.15f},{sine,.24f,.15f},.49f},
    {"Tide Gate", "Pad",
     {saw,.55f,sameOctave,.43f,.5f}, {pulse,.42f,sameOctave,.55f,.46f}, {triangle,.36f,octaveDown,.49f,.5f},
     {.29f,.45f,.82f,.47f}, {.62f,.22f,.56f,.32f,.37f,.65f,.43f}, noLfo,{sine,.38f,.28f},{pulse,.55f,.92f},.50f},

    {"Nylon Flick", "Pluck",
     {triangle,.85f,sameOctave,.5f,.5f}, {sine,.34f,octaveUp,.53f,.5f}, silentOsc,
     {.026f,.32f,.05f,.21f}, {.66f,.13f,.81f,.015f,.21f,.10f,.20f}, noLfo,noLfo,noLfo,.69f},
    {"Copper Pick", "Pluck",
     {saw,.55f,sameOctave,.48f,.5f}, {pulse,.44f,sameOctave,.55f,.39f}, {triangle,.23f,octaveUp,.54f,.5f},
     {.029f,.29f,.08f,.19f}, {.55f,.30f,.85f,.023f,.22f,0.f,.21f}, noLfo,noLfo,noLfo,.58f},
    {"Crystal Drop", "Pluck",
     {sine,.71f,sameOctave,.5f,.5f}, {sine,.43f,.9f,.60f,.5f}, {triangle,.18f,octaveUp,.44f,.5f},
     {.03f,.39f,.02f,.27f}, {.84f,.13f,.70f,.023f,.26f,.16f,.31f}, noLfo,noLfo,noLfo,.68f},
    {"Clock Tines", "Pluck",
     {pulse,.47f,sameOctave,.49f,.18f}, {triangle,.45f,octaveUp,.47f,.5f}, {sine,.25f,octaveDown,.5f,.5f},
     {.034f,.19f,.11f,.14f}, {.70f,.37f,.56f,.02f,.19f,.16f,.17f}, noLfo,noLfo,noLfo,.57f},

    {"Low Shell", "Percussion",
     {sine,.95f,octaveDown,.5f,.5f}, {triangle,.27f,sameOctave,.5f,.5f}, silentOsc,
     {.019f,.23f,0.f,.08f}, {.54f,.10f,.75f,.02f,.13f,0.f,.08f}, noLfo,noLfo,noLfo,.77f},
    {"Bit Rim", "Percussion",
     {pulse,.53f,octaveUp,.44f,.11f}, {pulse,.41f,.9f,.56f,.19f}, {sine,.17f,sameOctave,.5f,.5f},
     {.014f,.12f,0.f,.06f}, {.78f,.34f,.62f,.018f,.12f,0.f,.09f}, noLfo,noLfo,noLfo,.59f},
    {"Filter Beacon", "FX",
     {saw,.63f,sameOctave,.5f,.5f}, {pulse,.43f,octaveUp,.57f,.28f}, {sine,.21f,octaveDown,.5f,.5f},
     {.37f,.42f,.67f,.62f}, {.56f,.71f,.80f,.52f,.36f,.52f,.58f}, {triangle,.26f,.21f},{sine,.39f,.35f},noLfo,.41f},
    {"Voltage Down", "FX",
     {saw,.57f,octaveDown,.46f,.5f}, {triangle,.36f,sameOctave,.54f,.5f}, {pulse,.33f,octaveUp,.58f,.12f},
     {.16f,.53f,.06f,.56f}, {.54f,.57f,.87f,.31f,.46f,.14f,.41f}, {saw,.42f,.89f},{triangle,.45f,.41f},noLfo,.48f},
    {"808 Concrete", "Bass",
     {sine,.95f,octaveDown,.5f,.5f}, {triangle,.16f,octaveDown,.5f,.5f}, silentOsc,
     {.014f,.55f,.46f,.17f}, {.52f,.02f,.53f,.02f,.2f,.42f,.13f}, noLfo,noLfo,noLfo,.78f},
    {"Block Knock", "Bass",
     {sine,.88f,octaveDown,.5f,.5f}, {saw,.24f,sameOctave,.5f,.5f}, silentOsc,
     {.025f,.29f,.29f,.15f}, {.46f,.22f,.89f,.01f,.15f,.03f,.13f}, noLfo,noLfo,noLfo,.73f},
    {"Dusty Drawbar", "Keys",
     {sine,.82f,sameOctave,.5f,.5f}, {sine,.54f,octaveUp,.5f,.5f}, {triangle,.25f,octaveDown,.48f,.5f},
     {.04f,.30f,.79f,.21f}, {.65f,.09f,.55f,.03f,.22f,.45f,.21f}, {sine,.43f,.04f},noLfo,{sine,.43f,.32f},.65f},
    {"Corner Clav", "Keys",
     {pulse,.64f,sameOctave,.5f,.24f}, {triangle,.49f,sameOctave,.5f,.5f}, {pulse,.16f,octaveUp,.49f,.36f},
     {.015f,.26f,.12f,.13f}, {.57f,.29f,.87f,.01f,.18f,.09f,.12f}, noLfo,noLfo,noLfo,.56f},
    {"Tape Flute", "Lead",
     {sine,.85f,sameOctave,.5f,.5f}, {triangle,.24f,octaveUp,.52f,.5f}, silentOsc,
     {.17f,.22f,.72f,.27f}, {.73f,.04f,.54f,.12f,.30f,.62f,.23f}, {sine,.48f,.13f},noLfo,noLfo,.68f},
    {"Midnight Horn", "Lead",
     {saw,.53f,sameOctave,.47f,.5f}, {pulse,.44f,sameOctave,.55f,.44f}, {triangle,.40f,octaveDown,.5f,.5f},
     {.10f,.35f,.61f,.22f}, {.49f,.23f,.84f,.09f,.31f,.29f,.24f}, noLfo,{sine,.29f,.06f},noLfo,.57f},
    {"Projector Strings", "Pad",
     {saw,.55f,sameOctave,.45f,.5f}, {saw,.47f,sameOctave,.57f,.5f}, {triangle,.25f,octaveUp,.51f,.5f},
     {.37f,.45f,.75f,.48f}, {.51f,.14f,.63f,.35f,.41f,.54f,.47f}, {sine,.27f,.095f},{triangle,.19f,.13f},noLfo,.48f},
    {"Crate Pluck", "Pluck",
     {triangle,.8f,sameOctave,.5f,.5f}, {pulse,.23f,octaveUp,.54f,.17f}, {sine,.21f,octaveDown,.48f,.5f},
     {.026f,.32f,.07f,.24f}, {.48f,.22f,.83f,.01f,.20f,.11f,.25f}, noLfo,noLfo,noLfo,.7f}
};

inline constexpr bool usesPhaseModulation(Instrument type) {
    return type == Instrument::PhaseFM || type == Instrument::TrappezoidFM;
}

struct TrapPreset {
    const char* name;
    const char* category;
    int base;
    std::initializer_list<std::pair<size_t, float>> edits;
};

inline const TrapPreset trapBank[] = {
    {"Split Glass", "Pluck", 2, {{16,.19f},{18,.27f},{21,.82f},{23,.18f},{30,.30f},{31,.20f}}},
    {"Dusk Nylon", "Pluck", 2, {{5,triangle},{7,.5f},{10,triangle},{11,.1f},{16,.27f},{19,.43f},{21,.77f}}},
    {"Pin Drop", "Pluck", 0, {{0,pulse},{4,.21f},{6,.14f},{15,0.f},{16,.15f},{17,.04f},{19,.59f},{21,.88f},{23,.17f}}},
    {"Cold Keys", "Keys", 2, {{5,sine},{7,.7f},{8,.56f},{16,.44f},{17,.17f},{19,.64f},{28,.026f}}},
    {"Afterimage", "Pad", 3, {{15,.44f},{18,.76f},{19,.48f},{28,.035f},{30,.13f},{31,.52f},{33,.20f},{34,.12f}}},
    {"Vapor Choir", "Pad", 3, {{0,triangle},{5,pulse},{9,.37f},{12,.5f},{15,.57f},{18,.71f},{19,.39f},{20,.34f},{31,.59f}}},
    {"Red Fog", "Pad", 3, {{2,.3f},{12,.7f},{15,.61f},{18,.79f},{19,.52f},{20,.30f},{27,.19f},{28,.045f},{31,.47f}}},
    {"Low Halo", "Bass", 1, {{0,sine},{2,.3f},{7,.5f},{16,.43f},{17,.32f},{18,.2f},{19,.38f},{35,.62f}}},
    {"Night Signal", "Lead", 4, {{6,.18f},{7,.7f},{9,.26f},{16,.34f},{19,.53f},{27,.52f},{28,.063f},{34,.09f}}},
    {"Ghost Mallet", "Mallet", 2, {{6,.45f},{7,.5f},{11,.09f},{15,.012f},{16,.30f},{17,0.f},{24,.16f},{35,.59f}}},
    {"Southside Sub", "Bass", 1, {{0,sine},{1,.98f},{2,.3f},{5,triangle},{6,.17f},{7,.3f},{11,0.f},{15,.018f},{16,.54f},{17,.52f},{18,.17f},{19,.47f},{35,.76f}}},
    {"Alley Brass", "Lead", 0, {{0,saw},{5,pulse},{7,.5f},{8,.54f},{9,.32f},{10,triangle},{12,.3f},{15,.09f},{19,.5f},{21,.86f},{35,.53f}}},
    {"Blue Hour Keys", "Keys", 2, {{5,triangle},{6,.4f},{7,.5f},{10,sine},{11,.12f},{16,.44f},{17,.43f},{19,.48f},{33,.47f},{34,.23f},{35,.66f}}},
    {"Blacktop Bell", "Bell", 2, {{5,sine},{6,.45f},{7,.9f},{8,.61f},{10,triangle},{11,.15f},{15,.025f},{16,.31f},{17,0.f},{18,.46f},{19,.8f}}},
    {"Ghost Reed", "Lead", 4, {{0,sine},{5,triangle},{6,.26f},{7,.7f},{11,0.f},{15,.14f},{18,.31f},{19,.74f},{27,.46f},{28,.15f},{35,.66f}}},
    {"Corner Store Pluck", "Pluck", 2, {{0,triangle},{5,sine},{6,.33f},{7,.3f},{11,.06f},{16,.25f},{17,.05f},{18,.2f},{19,.41f},{21,.86f},{23,.14f}}},
    {"Sidewalk Choir", "Pad", 3, {{0,triangle},{5,pulse},{6,.25f},{9,.22f},{11,.23f},{12,.7f},{15,.5f},{18,.61f},{19,.49f},{28,.08f},{31,.22f}}},
    {"Dust Chamber", "Pad", 3, {{5,saw},{8,.65f},{10,triangle},{12,.3f},{15,.25f},{18,.59f},{19,.43f},{29,triangle},{30,.13f},{31,.39f},{34,.19f}}}
};

inline const TrapPreset trapFmBank[] = {
    {"Onyx Bell", "Bell", 2, {{5,.43f},{6,.51f},{8,.95f},{10,.82f},{11,.23f},{16,.32f},{17,.025f},{18,.44f}}},
    {"Ice Chips", "Pluck", 2, {{5,.32f},{6,.59f},{10,.67f},{11,.36f},{16,.18f},{17,.015f},{18,.24f},{19,.72f}}},
    {"Rubber Harp", "Pluck", 0, {{5,.19f},{6,.61f},{8,1.f},{10,.42f},{15,0.f},{16,.23f},{17,.06f},{21,.76f}}},
    {"Glass Marimba", "Mallet", 0, {{5,.33f},{6,.54f},{8,.96f},{10,.27f},{11,.13f},{16,.31f},{17,.035f},{18,.30f}}},
    {"Mercury Keys", "Keys", 0, {{5,.27f},{6,.45f},{10,.63f},{11,.28f},{16,.41f},{18,.35f},{33,.24f},{34,.09f}}},
    {"Sodium Sky", "Pad", 3, {{5,.34f},{6,.28f},{10,.44f},{11,.18f},{15,.47f},{18,.73f},{19,.55f},{30,.16f},{31,.48f}}},
    {"Signal Bloom", "Pad", 3, {{0,0.f},{5,.27f},{6,.51f},{10,.11f},{11,.21f},{15,.60f},{18,.79f},{28,.05f},{31,.40f}}},
    {"Velvet Relay", "Pad", 3, {{5,.19f},{6,.37f},{10,.27f},{11,.37f},{12,.57f},{15,.52f},{18,.69f},{33,.24f},{34,.29f}}},
    {"Floor Pressure", "Bass", 1, {{5,.19f},{6,.41f},{8,.94f},{11,.04f},{16,.44f},{17,.41f},{19,.48f}}},
    {"Laser Reed", "Lead", 4, {{5,.27f},{6,.50f},{10,.33f},{11,.34f},{14,.12f},{19,.64f},{27,.54f},{28,.04f}}},
    {"808 Wire", "Bass", 1, {{1,.95f},{2,.28f},{5,.19f},{6,.58f},{8,.76f},{10,.19f},{11,.09f},{15,.01f},{16,.51f},{17,.53f},{18,.14f},{19,.52f}}},
    {"Cinder Bell", "Bell", 2, {{5,.29f},{6,.73f},{7,.54f},{8,.95f},{10,.88f},{11,.35f},{15,.01f},{16,.39f},{17,0.f},{18,.39f},{35,.61f}}},
    {"Ring Money", "Bell", 2, {{0,1.f},{5,.68f},{6,.45f},{8,.96f},{10,.47f},{11,.75f},{16,.26f},{17,.02f},{18,.31f},{19,.65f},{35,.6f}}},
    {"Tape Tines", "Keys", 0, {{5,.34f},{6,.45f},{10,.53f},{11,.19f},{16,.44f},{17,.46f},{18,.28f},{19,.59f},{27,.31f},{28,.046f},{34,.16f}}},
    {"Night Mallet", "Mallet", 2, {{5,.41f},{6,.57f},{8,.91f},{10,.19f},{11,.11f},{15,.012f},{16,.22f},{17,.03f},{18,.19f},{19,.56f}}},
    {"Radio Whistle", "Lead", 0, {{5,.34f},{6,.11f},{10,.19f},{11,.08f},{15,.10f},{17,.82f},{19,.76f},{27,.51f},{28,.12f},{35,.68f}}},
    {"Rain Glass", "Pluck", 2, {{5,.26f},{6,.39f},{7,.52f},{10,.63f},{11,.42f},{15,.02f},{16,.31f},{17,.06f},{18,.36f},{35,.67f}}},
    {"After Hours Air", "Pad", 3, {{5,.13f},{6,.45f},{10,.35f},{11,.34f},{15,.43f},{18,.68f},{19,.52f},{28,.067f},{34,.14f}}}
};

inline const TrapPreset phaseExpansion[] = {
    {"Corner Sub", "Bass", 1, {{1,.95f},{2,.28f},{5,.19f},{6,.23f},{11,.02f},{15,.015f},{16,.55f},{17,.57f},{18,.17f},{19,.44f},{35,.79f}}},
    {"Warehouse 808", "Bass", 4, {{1,.96f},{2,.28f},{5,.19f},{6,.56f},{8,.91f},{10,.35f},{11,.13f},{15,.017f},{16,.44f},{17,.48f},{18,.17f},{19,.57f},{35,.65f}}},
    {"Milk Crate EP", "Keys", 0, {{5,.34f},{6,.39f},{8,.89f},{10,.59f},{11,.17f},{16,.49f},{17,.45f},{18,.33f},{19,.60f},{28,.032f},{34,.27f}}},
    {"Cassette Organ", "Keys", 3, {{5,.19f},{6,.34f},{10,.35f},{11,.21f},{15,.045f},{16,.26f},{17,.91f},{18,.17f},{19,.65f},{27,.38f},{28,.05f},{34,.30f}}},
    {"Porch Chimes", "Bell", 2, {{5,.42f},{6,.57f},{10,.72f},{11,.46f},{15,.013f},{16,.40f},{17,.015f},{18,.43f},{19,.65f},{35,.61f}}},
    {"Tight Pocket", "Pluck", 0, {{5,.35f},{6,.71f},{8,.91f},{10,.17f},{11,.08f},{15,.012f},{16,.23f},{17,.025f},{18,.17f},{19,.47f}}},
    {"Stairwell Flute", "Lead", 0, {{5,.19f},{6,.11f},{10,.39f},{11,.10f},{15,.13f},{16,.26f},{17,.80f},{18,.31f},{19,.77f},{27,.55f},{28,.14f}}},
    {"Film Choir", "Pad", 3, {{5,.19f},{6,.24f},{7,.55f},{10,.35f},{11,.31f},{15,.44f},{18,.64f},{19,.49f},{30,.19f},{31,.20f},{34,.14f}}}
};

inline constexpr std::array<const char*, 36> morphParameters {{
    "A POSITION", "A LEVEL", "A OCTAVE", "A FINE", "A UNISON", "A SPREAD",
    "B POSITION", "B LEVEL", "B OCTAVE", "B FINE", "B UNISON", "B SPREAD",
    "SUB LEVEL", "NOISE LEVEL", "SUB OCTAVE",
    "AMP ATTACK", "AMP DECAY", "AMP SUSTAIN", "AMP RELEASE",
    "CUTOFF", "RESONANCE", "ENV AMOUNT", "FILTER ATTACK", "FILTER DECAY", "FILTER SUSTAIN", "FILTER RELEASE",
    "LFO 1 WAVE", "PITCH RATE", "PITCH DEPTH",
    "LFO 2 WAVE", "FILTER RATE", "FILTER DEPTH",
    "LFO 3 WAVE", "SCAN RATE", "SCAN DEPTH", "OUTPUT"
}};

inline const TrapPreset morphBank[] = {
    {"Clean Start", "Init", 0, {}},
    {"Sub Merge", "Bass", 0, {{0,.24f},{2,.3f},{12,.59f},{14,.3f},{19,.44f},{17,.9f}}},
    {"Signal Lead", "Lead", 0, {{0,.55f},{4,.7f},{5,.26f},{6,.76f},{7,.37f},{10,.55f},{11,.19f},{19,.77f},{27,.49f},{28,.07f}}},
    {"Tape Keys", "Keys", 0, {{0,.26f},{6,.09f},{7,.36f},{8,.7f},{9,.46f},{13,.03f},{16,.39f},{17,.22f},{18,.34f},{20,.13f}}},
    {"Bright Cut", "Pluck", 0, {{0,.74f},{6,.38f},{7,.36f},{8,.7f},{16,.25f},{17,.06f},{19,.61f},{20,.36f},{21,.69f},{23,.24f}}},
    {"Phase Cloud", "Pad", 0, {{0,.65f},{4,1.f},{5,.49f},{6,.84f},{7,.33f},{10,.6f},{11,.34f},{15,.57f},{17,.72f},{18,.74f},{19,.58f},{33,.2f},{34,.39f}}},
    {"Dust Current", "Bass", 0, {{0,.81f},{2,.3f},{6,.43f},{7,.24f},{8,.3f},{12,.42f},{13,.08f},{19,.53f},{20,.33f},{33,.21f},{34,.30f}}},
    {"Window Light", "Bell", 0, {{0,1.f},{6,.89f},{7,.24f},{8,.9f},{16,.46f},{17,0.f},{18,.49f},{19,.82f},{33,.39f},{34,.20f}}}
};

inline constexpr std::array<const char*, 6> brassParameters {{
    "PRESSURE", "HUMANIZE", "AIR", "ATTACK", "RELEASE", "COLOR"
}};
struct BrassPreset {
    const char* name;
    const char* category;
    std::array<float, brassParameters.size()> controls;
    float output;
};
inline constexpr BrassPreset brassBank[] {
    {"Room Tuba", "Bass", {.72f,.65f,.24f,.32f,.28f,.26f}, .78f},
    {"Pocket Horn", "Lead", {.55f,.26f,.18f,.13f,.22f,.48f}, .77f},
    {"Brass Hit", "Stab", {.96f,.18f,.24f,.06f,.12f,.84f}, .65f},
    {"Velvet Flugel", "Lead", {.40f,.46f,.42f,.50f,.41f,.29f}, .85f},
    {"Alley Section", "Chords", {.81f,.74f,.38f,.28f,.35f,.69f}, .65f},
    {"Muted Room", "Lead", {.48f,.19f,.69f,.22f,.18f,.12f}, .86f},
    {"Slow Swell", "Pad", {.67f,.87f,.58f,.95f,.74f,.41f}, .71f},
    {"March Bass", "Bass", {.89f,.35f,.16f,.09f,.16f,.33f}, .76f},
    {"Air Reeds", "Lead", {.31f,.68f,.92f,.44f,.29f,.59f}, .89f},
    {"Chrome Fanfare", "Lead", {.99f,.57f,.32f,.24f,.40f,.96f}, .65f},
    {"Fog Horn", "Bass", {.56f,.94f,.38f,.66f,.58f,.17f}, .80f},
    {"Tape Brass", "Chords", {.65f,.83f,.55f,.31f,.47f,.38f}, .74f}
};

inline constexpr std::array<const char*, 21> fluteParameters {{
    "AIR", "BODY", "EDGE", "ATTACK", "RELEASE", "SUSTAIN", "VIBRATO", "VIB RATE", "SCOOP",
    "BUZZ", "FLUTTER", "DRONE", "LFO RATE", "LFO DEPTH", "LFO TARGET",
    "BLOOM", "DRIFT", "DOUBLE", "CHIFF", "REED", "SWELL"
}};
struct FlutePreset {
    const char* name;
    const char* category;
    std::array<float, fluteParameters.size()> controls;
    float output;
};
// Scoop is bipolar: below center rises into pitch, above center falls into pitch.
inline constexpr FlutePreset fluteBank[] {
    {"Midnight Bamboo", "Trap", {.63f,.27f,.44f,.21f,.25f,.76f,.22f,.43f,.25f,.06f,0.f,0.f,.24f,.25f,.12f,.81f,.53f,.36f,.68f,.28f,.08f}, .80f},
    {"Alley Piccolo", "Trap", {.20f,.39f,.90f,.03f,.08f,.62f,.08f,.70f,.51f,.28f,0.f,0.f,.33f,.18f,.38f,.46f,.16f,.08f,.79f,.58f,0.f}, .67f},
    {"Silk Concert", "Concert", {.21f,.19f,.22f,.28f,.31f,.91f,.21f,.42f,.49f,0.f,0.f,0.f,.23f,.18f,.87f,.72f,.42f,.36f,.23f,.09f,.44f}, .85f},
    {"Cinder Panpipe", "Panpipe", {.94f,.43f,.29f,.13f,.17f,.54f,.09f,.33f,.31f,0.f,0.f,.16f,.22f,.29f,.12f,.72f,.36f,.23f,.48f,.49f,.15f}, .84f},
    {"Tunnel Alto", "Low", {.35f,.10f,.13f,.39f,.33f,.96f,.29f,.24f,.29f,0.f,0.f,.36f,.20f,.37f,.38f,.70f,.38f,.32f,.21f,.47f,.54f}, .89f},
    {"Bamboo Breath", "Airy", {.92f,.17f,.16f,.61f,.39f,.85f,.36f,.27f,.16f}, .89f},
    {"Short Pocket", "Staccato", {.29f,.50f,.38f,.04f,.06f,.19f,.00f,.45f,.48f,.08f,0.f,0.f,.33f,.12f,.37f,.32f,.17f,0.f,.84f,.46f,0.f}, .79f},
    {"Ice Recorder", "Recorder", {.10f,.85f,.54f,.19f,.12f,.79f,.05f,.53f,.50f}, .72f},
    {"Rooftop Whistle", "Lead", {.39f,.06f,.30f,.32f,.27f,.84f,.53f,.48f,.09f}, .82f},
    {"Dusty Ney", "Airy", {.96f,.39f,.60f,.47f,.32f,.88f,.44f,.21f,.21f}, .78f},
    {"Chopped Reed", "Staccato", {.66f,.70f,.81f,.02f,.11f,.24f,.00f,.55f,.73f}, .72f},
    {"Cloud Call", "Lead", {.58f,.15f,.17f,.78f,.62f,.93f,.56f,.16f,.36f}, .86f},
    {"Night Ocarina", "Round", {.17f,.08f,.06f,.22f,.28f,.78f,.12f,.37f,.48f}, .90f},
    {"Overblown Cane", "Lead", {.72f,.81f,.98f,.17f,.19f,.85f,.18f,.58f,.60f}, .65f},
    {"Back Room Flute", "Trap", {.54f,.33f,.47f,.31f,.43f,.64f,.38f,.31f,.77f,.12f,.07f,0.f,.31f,.30f,.87f,.76f,.64f,.68f,.39f,.34f,.27f}, .81f},
    {"Silver Staccato", "Staccato", {.36f,.28f,.71f,.07f,.15f,.32f,.13f,.81f,.39f}, .76f},
    // World-inspired synth patches and experimental sound designs.
    {"Bansuri Low", "South Asia", {.44f,.13f,.16f,.43f,.30f,.91f,.32f,.30f,.22f,.00f,.00f,.00f,.23f,.20f,.12f}, .76f},
    {"Bansuri Trill", "South Asia", {.37f,.20f,.21f,.11f,.16f,.74f,.58f,.69f,.35f,.00f,.00f,.00f,.33f,.25f,.62f}, .76f},
    {"Bansuri Close", "South Asia", {.17f,.24f,.12f,.20f,.21f,.92f,.13f,.42f,.46f,.00f,.00f,.00f,.00f,.00f,.00f}, .76f},
    {"Venu Bright", "South Asia", {.32f,.50f,.58f,.12f,.13f,.86f,.34f,.63f,.39f,.14f,.04f,.00f,.00f,.00f,.00f}, .76f},
    {"Venu Attack", "South Asia", {.55f,.56f,.44f,.04f,.12f,.35f,.16f,.69f,.34f,.07f,.14f,.00f,.00f,.00f,.00f}, .76f},
    {"Shakuhachi Air", "East Asia", {.95f,.12f,.31f,.47f,.29f,.77f,.24f,.28f,.09f,.00f,.12f,.00f,.25f,.27f,.12f}, .76f},
    {"Shakuhachi Burst", "East Asia", {1.f,.40f,.69f,.08f,.23f,.44f,.17f,.49f,.16f,.03f,.22f,.00f,.00f,.00f,.00f}, .76f},
    {"Shakuhachi Low", "East Asia", {.67f,.18f,.19f,.64f,.41f,.88f,.36f,.22f,.24f,.00f,.00f,.11f,.13f,.18f,.37f}, .76f},
    {"Dizi Membrane", "East Asia", {.28f,.36f,.54f,.12f,.20f,.91f,.20f,.54f,.40f,.87f,.00f,.00f,.00f,.00f,.00f}, .69f},
    {"Dizi Flick", "East Asia", {.45f,.69f,.67f,.04f,.11f,.40f,.10f,.70f,.61f,.63f,.11f,.00f,.00f,.00f,.00f}, .69f},
    {"Xiao Still", "East Asia", {.33f,.09f,.08f,.52f,.32f,.92f,.14f,.26f,.43f,.00f,.00f,.00f,.18f,.14f,.87f}, .76f},
    {"Suling Mist", "SE Asia", {.70f,.21f,.27f,.39f,.34f,.84f,.38f,.30f,.17f,.12f,.00f,.03f,.17f,.32f,.12f}, .76f},
    {"Suling Fast", "SE Asia", {.44f,.53f,.69f,.07f,.17f,.68f,.12f,.69f,.47f,.22f,.10f,.00f,.22f,.22f,.37f}, .76f},
    {"Khlui Soft", "SE Asia", {.23f,.35f,.21f,.25f,.23f,.87f,.12f,.35f,.47f,.04f,.00f,.00f,.00f,.00f,.00f}, .76f},
    {"Sao Truc Flick", "SE Asia", {.38f,.52f,.73f,.09f,.19f,.59f,.33f,.56f,.67f,.29f,.00f,.00f,.29f,.33f,.37f}, .76f},
    {"Ney Close", "West Asia", {.80f,.35f,.37f,.34f,.18f,.88f,.31f,.41f,.29f,.06f,.00f,.00f,.23f,.28f,.12f}, .76f},
    {"Ney Overblown", "West Asia", {.86f,.55f,.83f,.15f,.21f,.76f,.40f,.56f,.13f,.49f,.25f,.00f,.32f,.34f,.37f}, .76f},
    {"Ney Soft Grit", "West Asia", {.65f,.20f,.29f,.58f,.32f,.90f,.21f,.20f,.26f,.23f,.00f,.00f,.14f,.23f,.12f}, .76f},
    {"Kaval Clear", "Balkans", {.39f,.34f,.33f,.28f,.20f,.91f,.14f,.36f,.46f,.12f,.00f,.00f,.00f,.00f,.00f}, .76f},
    {"Kaval Low", "Balkans", {.57f,.42f,.22f,.41f,.32f,.95f,.27f,.30f,.34f,.16f,.00f,.27f,.14f,.12f,.87f}, .76f},
    {"Fujara Shadow", "Europe", {.47f,.20f,.66f,.50f,.43f,.92f,.39f,.25f,.24f,.27f,.08f,.52f,.12f,.22f,.37f}, .69f},
    {"Tin Whistle Snap", "Europe", {.18f,.37f,.67f,.05f,.10f,.67f,.09f,.54f,.43f,.10f,.00f,.00f,.00f,.00f,.00f}, .76f},
    {"Low Whistle", "Europe", {.47f,.15f,.14f,.35f,.27f,.94f,.25f,.31f,.42f,.00f,.00f,.09f,.00f,.00f,.00f}, .76f},
    {"Quena Dawn", "Andes", {.57f,.38f,.45f,.28f,.33f,.81f,.37f,.48f,.29f,.13f,.00f,.00f,.25f,.19f,.12f}, .76f},
    {"Quena High", "Andes", {.72f,.48f,.73f,.09f,.19f,.61f,.20f,.55f,.36f,.20f,.09f,.00f,.00f,.00f,.00f}, .76f},
    {"Siku Pair", "Andes", {.80f,.22f,.47f,.16f,.19f,.72f,.11f,.37f,.39f,.05f,.00f,.42f,.00f,.00f,.00f}, .76f},
    {"Antara Breeze", "Andes", {.91f,.27f,.19f,.34f,.25f,.77f,.11f,.32f,.34f,.00f,.00f,.15f,.31f,.24f,.12f}, .76f},
    {"Andean Clay", "Andes", {.35f,.11f,.06f,.18f,.37f,.91f,.17f,.34f,.49f,.00f,.00f,.05f,.00f,.00f,.00f}, .76f},
    {"Courting Flute", "N America", {.42f,.13f,.17f,.30f,.29f,.85f,.39f,.29f,.28f,.00f,.00f,.00f,.24f,.18f,.62f}, .76f},
    {"Cedar Double", "N America", {.46f,.19f,.22f,.38f,.44f,.94f,.26f,.30f,.35f,.00f,.00f,.58f,.00f,.00f,.00f}, .69f},
    {"Fula Breath", "W Africa", {.96f,.55f,.78f,.16f,.21f,.69f,.25f,.53f,.32f,.46f,.75f,.00f,.00f,.00f,.00f}, .76f},
    {"Fula Low Call", "W Africa", {.81f,.57f,.56f,.28f,.30f,.81f,.44f,.38f,.20f,.34f,.52f,.22f,.21f,.30f,.87f}, .69f},
    {"Koauau Call", "Oceania", {.69f,.24f,.37f,.32f,.27f,.74f,.29f,.35f,.25f,.18f,.00f,.00f,.00f,.00f,.00f}, .76f},
    {"Putorino Air", "Oceania", {.91f,.41f,.64f,.40f,.42f,.82f,.23f,.36f,.21f,.34f,.16f,.12f,.22f,.26f,.12f}, .76f},
    {"Island Panpipe", "Oceania", {.84f,.22f,.26f,.23f,.25f,.68f,.11f,.33f,.41f,.04f,.00f,.34f,.00f,.00f,.00f}, .76f},
    {"Ghost Piccolo", "Weird", {.07f,.62f,.94f,.08f,.60f,.42f,.37f,.79f,.72f,.52f,.00f,.00f,.64f,.76f,.62f}, .69f},
    {"Broken Membrane", "Weird", {.56f,.87f,.82f,.05f,.19f,.61f,.12f,.58f,.60f,1.f,.43f,.00f,.57f,.75f,.37f}, .69f},
    {"Subway Flutter", "Weird", {.90f,.57f,.63f,.24f,.48f,.74f,.31f,.37f,.20f,.44f,.97f,.57f,.00f,.00f,.00f}, .69f},
    {"Bottled Comet", "Weird", {.19f,.24f,.66f,.66f,.75f,.89f,.52f,.42f,.93f,.73f,.15f,.00f,.29f,.83f,.62f}, .69f},
    {"Breath Tremor", "Weird", {.94f,.24f,.28f,.31f,.22f,.88f,.17f,.31f,.27f,.00f,.00f,.00f,.72f,.89f,.12f}, .76f},
    {"Rusty Organ Pipe", "Weird", {.14f,.91f,.80f,.44f,.29f,1.f,.00f,.32f,.50f,.97f,.00f,.95f,.37f,.48f,.87f}, .69f},
    {"Whisper Circuit", "Weird", {.89f,.11f,.13f,.62f,.80f,.80f,.20f,.38f,.17f,.04f,.00f,.24f,.49f,1.f,.12f}, .76f},
    {"Vacuum Whistle", "Weird", {.04f,.07f,.31f,.53f,.53f,.92f,.59f,.74f,.04f,.07f,.00f,.00f,.73f,.74f,.62f}, .76f},
    {"Paper Rotor", "Weird", {.74f,.56f,.59f,.16f,.26f,.72f,.09f,.41f,.49f,.57f,.91f,.00f,.56f,.76f,.87f}, .69f},
    {"Glass Morse", "Weird", {.29f,.28f,.79f,.03f,.11f,.13f,.00f,.45f,.63f,.52f,.14f,.00f,.83f,.68f,.87f}, .69f},
    {"Two Moons", "Weird", {.42f,.29f,.47f,.55f,.62f,.95f,.26f,.24f,.35f,.17f,.00f,.86f,.20f,.72f,.87f}, .69f},
    {"Vapor Bansuri", "Weird", {.60f,.15f,.30f,.83f,.85f,.98f,.51f,.25f,.26f,.00f,.00f,.29f,.16f,.58f,.12f}, .76f},
    {"Bent Straw", "Weird", {.65f,.79f,.93f,.07f,.18f,.48f,.32f,.74f,.02f,.85f,.38f,.00f,.68f,.79f,.37f}, .69f},
    {"Bamboo Pan Flute", "Panpipe", {.88f,.23f,.23f,.22f,.25f,.79f,.13f,.29f,.33f,.02f,.00f,.10f,.29f,.20f,.12f}, .83f},
    {"Irish Wood Flute", "Celtic", {.57f,.37f,.25f,.14f,.20f,.83f,.20f,.51f,.27f,.07f,.00f,.00f,.16f,.12f,.12f}, .81f},
    {"Irish Cut Flute", "Celtic", {.48f,.54f,.45f,.04f,.11f,.63f,.08f,.65f,.40f,.15f,.00f,.00f,.34f,.17f,.37f}, .77f},
    {"Boxwood Recorder", "Recorder", {.08f,.68f,.30f,.12f,.10f,.89f,.03f,.33f,.49f,.09f,.00f,.00f,.00f,.00f,.00f}, .78f},
    {"Tin Whistle Air", "Celtic", {.47f,.21f,.73f,.13f,.17f,.75f,.25f,.60f,.36f,.09f,.00f,.00f,.20f,.11f,.12f}, .76f},
    {"French Flageolet", "Europe", {.15f,.33f,.50f,.08f,.16f,.82f,.07f,.42f,.46f,.27f,.00f,.00f,.00f,.00f,.00f}, .78f},
    {"Sopilka Clear", "Europe", {.26f,.57f,.61f,.10f,.15f,.88f,.10f,.44f,.39f,.19f,.00f,.00f,.00f,.00f,.00f}, .76f},
    {"Sopilka Dance", "Europe", {.32f,.66f,.70f,.03f,.08f,.47f,.12f,.65f,.57f,.29f,.03f,.00f,.33f,.23f,.87f}, .72f},
    {"Afterhours Bamboo", "Trap", {.62f,.29f,.67f,.14f,.20f,.69f,.25f,.44f,.20f,.13f,.00f,.00f,.35f,.25f,.37f,.82f,.46f,.26f,.92f,.50f,.06f}, .78f},
    {"Glass Alley", "Trap", {.29f,.76f,.72f,.04f,.17f,.47f,.13f,.58f,.38f,.37f,.00f,.00f,.58f,.30f,.87f,.55f,.22f,.37f,.69f,.78f,.00f}, .78f},
    {"Smoke Signal", "Trap", {.76f,.35f,.27f,.21f,.29f,.83f,.48f,.52f,.18f,.00f,.12f,.18f,.28f,.41f,.12f,.79f,.61f,.00f,.73f,.22f,.23f}, .78f},
    {"Pocket Dizi", "Trap", {.38f,.45f,.74f,.04f,.13f,.40f,.11f,.72f,.67f,.81f,.08f,.00f,.41f,.36f,.37f,.61f,.24f,.12f,.88f,.88f,.08f}, .78f},
    {"Dust Loop", "Hip-Hop", {.55f,.36f,.31f,.22f,.32f,.68f,.31f,.34f,.43f,.14f,.00f,.00f,.24f,.51f,.87f,.56f,.72f,.45f,.46f,.26f,.27f}, .78f},
    {"Tape Reed", "Hip-Hop", {.49f,.60f,.47f,.13f,.25f,.76f,.21f,.33f,.27f,.07f,.11f,.00f,.31f,.46f,.62f,.70f,.82f,.51f,.44f,.52f,.16f}, .78f},
    {"Corner Pan", "Hip-Hop", {.79f,.24f,.33f,.08f,.18f,.54f,.14f,.36f,.38f,.00f,.00f,.33f,.30f,.35f,.12f,.53f,.48f,.22f,.79f,.25f,.20f}, .78f},
    {"Needle Whistle", "Hip-Hop", {.24f,.23f,.72f,.08f,.30f,.63f,.44f,.53f,.68f,.06f,.00f,.00f,.23f,.43f,.62f,.71f,.92f,.13f,.55f,.42f,.12f}, .78f},
    {"Silk Duet", "R&B", {.33f,.20f,.36f,.31f,.50f,.89f,.33f,.39f,.32f,.00f,.00f,.00f,.26f,.46f,.87f,.79f,.58f,.72f,.23f,.20f,.65f}, .78f},
    {"Velvet Breath", "R&B", {.72f,.22f,.17f,.42f,.38f,.92f,.45f,.42f,.26f,.00f,.00f,.00f,.22f,.55f,.12f,.96f,.65f,.37f,.37f,.18f,.60f}, .78f},
    {"Night Choir", "R&B", {.40f,.26f,.23f,.49f,.67f,.93f,.36f,.32f,.41f,.00f,.00f,.69f,.15f,.29f,.37f,.89f,.42f,.70f,.16f,.22f,.81f}, .78f},
    {"Slow Ember", "R&B", {.55f,.38f,.33f,.57f,.48f,.90f,.47f,.46f,.12f,.00f,.00f,.00f,.18f,.52f,.87f,.88f,.56f,.29f,.32f,.47f,.92f}, .78f}
};

inline constexpr std::array<const char*, 9> bellParameters {{
    "PROFILE", "BRIGHT", "RING", "MALLET", "STRIKE", "DAMP", "SPREAD", "HUM", "SHIMMER"
}};
struct BellPreset {
    const char* name;
    const char* category;
    std::array<float, bellParameters.size()> controls;
    float output;
};
// Profile, brightness, ring, mallet hardness, strike noise, damping,
// partial spacing, low hum and shimmer.
inline constexpr BellPreset bellBank[] {
    {"Cathedral Toll", "Church", {.0625f,.36f,.96f,.48f,.31f,.07f,.46f,.86f,.18f}, .75f},
    {"Tower Bronze", "Church", {.0625f,.64f,.88f,.77f,.48f,.14f,.59f,.73f,.24f}, .71f},
    {"Low Sanctuary", "Church", {.0625f,.22f,.90f,.27f,.24f,.12f,.39f,.98f,.32f}, .77f},
    {"Chapel Strike", "Church", {.0625f,.78f,.62f,.87f,.59f,.37f,.53f,.48f,.10f}, .71f},
    {"Midnight Carillon", "Church", {.0625f,.63f,.79f,.61f,.34f,.18f,.75f,.41f,.37f}, .68f},
    {"Silver Handbell", "Handbell", {.1875f,.65f,.68f,.56f,.24f,.22f,.48f,.16f,.19f}, .76f},
    {"Handbell Choir", "Handbell", {.1875f,.45f,.82f,.39f,.15f,.05f,.39f,.20f,.59f}, .72f},
    {"Felt Handbell", "Handbell", {.1875f,.32f,.69f,.16f,.12f,.34f,.34f,.27f,.20f}, .83f},
    {"Desklight Bell", "Handbell", {.1875f,.83f,.44f,.81f,.52f,.54f,.58f,.08f,.10f}, .75f},
    {"Tubular Strike", "Chime", {.3125f,.71f,.77f,.76f,.36f,.23f,.50f,.11f,.11f}, .75f},
    {"Clock Chimes", "Chime", {.3125f,.52f,.60f,.60f,.24f,.35f,.40f,.08f,.31f}, .79f},
    {"Wind Chime", "Chime", {.3125f,.85f,.82f,.38f,.20f,.15f,.95f,.02f,.87f}, .70f},
    {"Short Tube", "Chime", {.3125f,.64f,.34f,.95f,.58f,.51f,.32f,.06f,.12f}, .78f},
    {"Temple Bronze", "Bronze", {.4375f,.44f,.96f,.40f,.19f,.09f,.81f,.82f,.36f}, .75f},
    {"Courtyard Bell", "Bronze", {.4375f,.64f,.71f,.75f,.52f,.24f,.69f,.61f,.18f}, .74f},
    {"Copper Dome", "Bronze", {.4375f,.46f,.54f,.70f,.34f,.47f,.36f,.47f,.28f}, .78f},
    {"Ship Bell", "Bronze", {.4375f,.81f,.67f,.82f,.47f,.33f,.54f,.24f,.21f}, .71f},
    {"Sleigh Jingle", "Percussion", {.5625f,.93f,.35f,.88f,.92f,.44f,.79f,.05f,.66f}, .71f},
    {"Ankle Bells", "Percussion", {.5625f,.74f,.25f,.69f,.88f,.59f,.92f,.17f,.44f}, .75f},
    {"Crotal Ring", "Percussion", {.5625f,.82f,.56f,.73f,.56f,.26f,.43f,.12f,.48f}, .74f},
    {"Dry Cowbell", "Cowbell", {.6875f,.80f,.20f,.90f,.26f,.66f,.51f,.07f,0.f}, .83f},
    {"Steel Cowbell", "Cowbell", {.6875f,.77f,.36f,.82f,.35f,.39f,.62f,.17f,.11f}, .78f},
    {"808 Cowbell", "Trap", {.6875f,.94f,.29f,.80f,.04f,.39f,.57f,0.f,.03f}, .79f},
    {"Glass Cathedral", "Glass", {.8125f,.80f,.82f,.49f,.12f,.14f,.68f,.09f,.66f}, .72f},
    {"Crystal Drop", "Glass", {.8125f,.62f,.46f,.51f,.17f,.39f,.41f,.06f,.38f}, .80f},
    {"Ice Mallet", "Glass", {.8125f,.92f,.53f,.92f,.33f,.33f,.66f,.10f,.72f}, .72f},
    {"Atlanta Glass", "Trap", {.8125f,.90f,.56f,.82f,.32f,.47f,.86f,.09f,.33f}, .76f},
    {"Velvet Bowl", "Bowl", {.9375f,.30f,.99f,.16f,.10f,.08f,.42f,.53f,.39f}, .79f},
    {"Silver Bowl", "Bowl", {.9375f,.57f,.93f,.39f,.17f,.12f,.72f,.45f,.74f}, .75f},
    {"Afterhours Bell", "R&B", {.9375f,.42f,.76f,.24f,.09f,.21f,.48f,.37f,.61f}, .78f},
    {"Dusty Chapel", "Hip-Hop", {.0625f,.26f,.60f,.35f,.28f,.44f,.65f,.68f,.24f}, .80f},
    {"Porcelain Hook", "Trap", {.1875f,.72f,.52f,.54f,.22f,.37f,.96f,.14f,.52f}, .78f}
};

inline bool isMorph808(Instrument type, int presetIndex) {
    const int first = int(std::size(morphBank));
    return type == Instrument::Morph && presetIndex >= first &&
           presetIndex < first + int(factory_design::voicesPerStyle);
}

inline constexpr size_t bassDrumControls[] {0, 21, 1, 15, 16, 18, 2, 3, 35};
inline constexpr const char* bassDrumLabels[] {
    "DRIVE", "PUNCH", "LEVEL", "ATTACK", "LENGTH", "RELEASE", "OCTAVE", "FINE", "OUTPUT"
};

inline constexpr std::array<const char*, 3> roomKeysLabels {{"BRIGHT", "RELEASE", "OUTPUT"}};
inline constexpr std::array<const char*, 3> roomKeysPresets {{"Room Piano", "Soft Piano", "Bright Piano"}};

inline int instrumentParameterCount(Instrument type, int presetIndex = 0) {
    if (type == Instrument::RoomKeys) return int(roomKeysLabels.size());
    if (type == Instrument::Cathedral) return int(bellParameters.size());
    if (isMorph808(type, presetIndex)) return int(std::size(bassDrumControls));
    if (type == Instrument::Windpipe) return int(fluteParameters.size());
    return type == Instrument::BrassLabMini ? int(brassParameters.size()) : int(parameters.size());
}

inline size_t legacyPresetCount(Instrument type) {
    if (type == Instrument::RoomKeys) return roomKeysPresets.size();
    if (type == Instrument::Cathedral) return std::size(bellBank);
    if (type == Instrument::Windpipe) return std::size(fluteBank);
    if (type == Instrument::BrassLabMini) return std::size(brassBank);
    if (type == Instrument::Morph) return std::size(morphBank);
    if (type == Instrument::XLand) return opensampl_xland::programCount;
    if (type == Instrument::Trappezoid) return std::size(trapBank);
    if (type == Instrument::TrappezoidFM) return std::size(trapFmBank);
    return type == Instrument::PhaseFM ? fmPresets.size() + std::size(phaseExpansion) :
        originalPresets.size() + std::size(triadFactoryBank);
}
inline size_t presetCount(Instrument type) {
    const auto legacy = legacyPresetCount(type);
    if (type == Instrument::RoomKeys) return legacy;
    if (type == Instrument::XLand || type == Instrument::SampleKit || type == Instrument::BrassLabMini || type == Instrument::Windpipe || type == Instrument::Cathedral) return legacy;
    return legacy + (type == Instrument::Morph ? factory_design::morphCount : factory_design::synthCount);
}

inline const factory_design::Style& expansionStyle(Instrument type, size_t index) {
    using namespace factory_design;
    if (type == Instrument::Morph) return styles[index / voicesPerStyle];
    // Each engine gets three patches in every style, drawn from different voices.
    return styles[(index + 3 * size_t(type)) % std::size(styles)];
}

inline const char* expansionName(Instrument type, size_t index) {
    using namespace factory_design;
    if (type == Instrument::Morph) {
        constexpr const char* signature808s[] {"Atlanta 808", "Atlanta Long 808", "Atlanta Burn 808"};
        if (index < std::size(signature808s)) return signature808s[index];
    }
    static const auto labels = [] {
        std::array<std::array<std::string, morphCount>, names.size()> result;
        for (const auto engine : {Instrument::Morph, Instrument::Triad3, Instrument::PhaseFM,
                                  Instrument::Trappezoid, Instrument::TrappezoidFM}) {
            const size_t count = engine == Instrument::Morph ? morphCount : synthCount;
            for (size_t i = 0; i < count; ++i)
                result[size_t(engine)][i] = std::string(voices[i % voicesPerStyle].name) +
                                            " " + expansionStyle(engine, i).name;
        }
        return result;
    }();
    return labels[size_t(type)][index].c_str();
}

inline const char* presetName(Instrument type, size_t index) {
    if (type == Instrument::RoomKeys) return roomKeysPresets[index];
    if (type == Instrument::Cathedral) return bellBank[index].name;
    if (type == Instrument::Windpipe) return fluteBank[index].name;
    if (type == Instrument::BrassLabMini) return brassBank[index].name;
    if (index >= legacyPresetCount(type) && index < presetCount(type))
        return expansionName(type, index - legacyPresetCount(type));
    if (type == Instrument::Morph) return morphBank[index].name;
    if (type == Instrument::XLand) {
        using namespace opensampl_xland;
        return index < sdPresetCount ? presetNames[index] : expansionPrograms[index - sdPresetCount].name;
    }
    if (type == Instrument::Trappezoid) return trapBank[index].name;
    if (type == Instrument::TrappezoidFM) return trapFmBank[index].name;
    if (type == Instrument::PhaseFM) return index < fmPresets.size() ? fmPresets[index] :
        phaseExpansion[index - fmPresets.size()].name;
    return index < originalPresets.size() ? originalPresets[index] :
        triadFactoryBank[index - originalPresets.size()].name;
}
inline const char* presetCategory(Instrument type, size_t index) {
    if (type == Instrument::RoomKeys) return "Piano";
    if (type == Instrument::Cathedral) return bellBank[index].category;
    if (type == Instrument::Windpipe) return fluteBank[index].category;
    if (type == Instrument::BrassLabMini) return brassBank[index].category;
    if (index >= legacyPresetCount(type) && index < presetCount(type))
        return expansionStyle(type, index - legacyPresetCount(type)).category;
    if (type == Instrument::Morph) return morphBank[index].category;
    if (type == Instrument::XLand) {
        using namespace opensampl_xland;
        if (index >= sdPresetCount) return expansionPrograms[index - sdPresetCount].category;
        const std::string_view name = presetNames[index];
        if (name.substr(0, 5) == "TRAP ") return "TRAP";
        if (name.substr(0, 4) == "HIP ") return "HIP HOP";
        if (name.substr(0, 4) == "RNB ") return "R&B";
        return "FACTORY";
    }
    if (type == Instrument::Trappezoid) return trapBank[index].category;
    if (type == Instrument::TrappezoidFM) return trapFmBank[index].category;
    if (type == Instrument::PhaseFM) return index < fmPresets.size() ? "Phase FM" :
        phaseExpansion[index - fmPresets.size()].category;
    static constexpr const char* originalCategories[] = {"Lead", "Bass", "Keys", "Pad", "Lead"};
    return index < originalPresets.size() ? originalCategories[index] :
        triadFactoryBank[index - originalPresets.size()].category;
}

inline Controls preset(int index) {
    if (index >= int(originalPresets.size()) && index < int(legacyPresetCount(Instrument::Triad3))) {
        const auto& entry = triadFactoryBank[size_t(index) - originalPresets.size()];
        Controls controls {};
        const auto copy = [&](size_t offset, const auto& group) {
            std::copy(group.begin(), group.end(), controls.begin() + offset);
        };
        copy(0, entry.osc1);
        copy(5, entry.osc2);
        copy(10, entry.osc3);
        copy(15, entry.amp);
        copy(19, entry.filter);
        copy(26, entry.pitchLfo);
        copy(29, entry.filterLfo);
        copy(32, entry.ampLfo);
        controls[35] = entry.output;
        return controls;
    }
    Controls p {{
        .625f,.68f,.5f,.5f,.5f, .875f,.30f,.3f,.60f,.45f, .375f,.18f,.7f,.42f,.5f,
        .05f,.24f,.66f,.25f, .75f,.18f,.55f,.04f,.27f,.52f,.29f,
        .125f,.62f,.035f, .125f,.32f,.12f, .125f,.45f,0.f,.50f
    }};
    switch (index) {
        case 1: p[0]=.375f; p[5]=.125f; p[10]=.875f; p[11]=.06f;
            p[19]=.45f; p[16]=.16f; p[17]=.84f; p[18]=.17f; p[28]=0.f; break;
        case 2: p[0]=.125f; p[5]=.375f; p[10]=.125f; p[12]=.9f;
            p[16]=.33f; p[17]=.05f; p[18]=.31f; p[19]=.83f; p[28]=0.f; break;
        case 3: p[5]=.625f; p[7]=.5f; p[8]=.30f; p[15]=.49f; p[18]=.65f;
            p[19]=.54f; p[22]=.42f; p[30]=.20f; p[31]=.35f; p[34]=.15f; break;
        case 4: p[0]=.875f; p[4]=.29f; p[5]=.625f; p[7]=.5f;
            p[19]=.60f; p[20]=.44f; p[31]=.26f; p[34]=.30f; break;
        default: break;
    }
    return p;
}
inline float fmRatio(float value) {
    constexpr std::array<float,13> ratios {{.25f,.5f,1.f,1.5f,2.f,2.5f,3.f,4.f,5.f,6.f,7.f,8.f,12.f}};
    return ratios[size_t(std::clamp(int(value * ratios.size()), 0, int(ratios.size()) - 1))];
}
inline Controls fmPreset(int index) {
    Controls p {{
        0.f,.86f,.5f,.5f,.64f, .35f,.38f,.5f,.84f,.06f, .50f,.22f,.5f,.95f,.10f,
        .035f,.44f,.40f,.27f, .94f,.05f,.5f,.025f,.31f,.18f,.23f,
        .125f,.43f,0.f, .125f,.30f,0.f, .125f,.42f,0.f,.72f
    }};
    switch (index) {
        case 1: p[2]=.28f; p[5]=.19f; p[6]=.26f; p[11]=.05f; p[17]=.85f; p[18]=.16f; break;
        case 2: p[5]=.43f; p[10]=.81f; p[11]=.50f; p[12]=.73f; p[17]=.03f; p[18]=.55f; break;
        case 3: p[0]=1.f; p[5]=.19f; p[10]=.12f; p[15]=.52f; p[18]=.63f; p[22]=.46f; p[34]=.15f; break;
        case 4: p[0]=1.f; p[5]=.19f; p[10]=.34f; p[6]=.78f; p[11]=.55f; p[14]=.33f; p[19]=.72f; break;
        default: break;
    }
    return p;
}

inline Controls expansionPreset(Instrument type, size_t index) {
    using namespace factory_design;
    const Voice& voice = voices[index % voicesPerStyle];
    const Style& style = expansionStyle(type, index);
    const auto& amp = style.amp;
    const bool bass = style.octaveA < sameOctave;
    const bool attackOnly = amp[2] < .1f;
    const float tone = .40f * voice.color + .60f * style.cutoff;
    const float amount = style.contour;
    const float motion = voice.movement;
    const float sweepRate = .13f + motion * .51f;
    const float scanRate = .11f + (1.f - motion) * .51f;
    const float attack = amp[0] * (.74f + .47f * motion);
    const float decay = amp[1] * (.75f + .47f * voice.color);
    const float resonance = voice.resonance * (bass ? .74f : .90f);
    const float blend = voice.blend * (style.sub > .7f ? .37f : .85f);
    const float body = voice.sub * style.sub;
    const float noise = voice.noise * style.noise;
    const float output = style.output - .13f * voice.blend;

    Controls controls {{
        voice.tableA, .76f, style.octaveA, .5f, style.unison, style.spread,
        voice.tableB, blend, style.octaveB, voice.fine, style.unison * .60f, style.spread * .77f,
        body, noise, octaveDown,
        attack, decay, amp[2], amp[3],
        tone, resonance, amount, attack * .70f, style.filterDecay, attackOnly ? .08f : .48f, amp[3],
        sine, .45f + motion * .16f, style.vibrato,
        triangle, sweepRate, style.sweep * motion,
        sine, scanRate, style.scan * motion, output
    }};
    if (type == Instrument::Morph) {
        if (&style == &styles[0]) {
            controls[0] = .30f + voice.tableA * .66f;
            controls[1] = .94f;
            controls[2] = .1f; // Center of the -2 octave range.
            controls[15] = .019f + voice.noise * .15f;
            controls[16] = .54f + voice.sub * .32f;
            controls[18] = .26f + voice.blend * .12f;
            controls[21] = .57f + .39f * voice.movement;
            controls[35] = .89f - voice.tableA * .12f;
            if (index < 3) {
                constexpr float drive[] {.72f, .81f, 1.f};
                constexpr float length[] {.72f, .91f, .78f};
                controls[0] = drive[index];
                controls[16] = length[index];
                controls[18] = .35f;
                controls[21] = .73f;
            }
        }
        return controls;
    }

    if (usesPhaseModulation(type)) {
        const bool series = type == Instrument::TrappezoidFM ? voice.tableB > .45f : voice.tableA > .48f;
        const float attackHarmonics = (bass ? .12f : .24f) + voice.tableA * .34f;
        const float secondRatio = attackOnly ? .44f + voice.tableB * .53f : .12f + voice.tableB * .34f;
        controls[0] = series ? 1.f : 0.f;
        controls[1] = .89f;
        controls[3] = .5f;
        controls[4] = .36f + attackHarmonics * .55f;
        controls[5] = bass ? .19f : .19f + voice.tableA * .49f;
        controls[6] = attackHarmonics;
        controls[7] = style.octaveA < style.octaveB ? voice.fine : .5f;
        controls[8] = attackOnly ? .95f : .32f + motion * .62f;
        controls[9] = resonance * .37f;
        controls[10] = secondRatio;
        controls[11] = blend * (series ? .59f : .82f);
        controls[12] = voice.fine;
        controls[13] = .25f + voice.color * .70f;
        controls[14] = noise * .48f;
    } else {
        const float leadWave = type == Instrument::Trappezoid ? voice.tableB : voice.tableA;
        const float layerWave = type == Instrument::Trappezoid ? voice.tableA : voice.tableB;
        controls[0] = style.sub > .7f ? sine : leadWave;
        controls[4] = .25f + .52f * voice.color;
        controls[5] = layerWave;
        controls[6] = style.sub > .7f ? blend + .07f : blend;
        controls[7] = style.octaveB;
        controls[8] = voice.fine;
        controls[9] = .21f + .57f * motion;
        controls[10] = bass ? sine : triangle;
        controls[11] = bass ? body : .10f + voice.blend * .18f;
        controls[12] = bass ? octaveDown : (attackOnly ? octaveUp : octaveDown);
        controls[13] = .5f;
        controls[14] = .5f;
    }
    controls[34] *= .55f; // The third LFO modulates amplitude on the other engines.
    return controls;
}

inline Controls instrumentPreset(Instrument type, int index) {
    if (type == Instrument::RoomKeys) {
        Controls controls {};
        static constexpr float brightness[] {.56f, .26f, .87f};
        controls[0] = brightness[std::clamp(index, 0, 2)];
        controls[1] = .32f;
        controls[2] = .82f;
        controls.back() = .82f;
        return controls;
    }
    if (type == Instrument::Cathedral) {
        const auto& entry = bellBank[index];
        Controls controls {};
        std::copy(entry.controls.begin(), entry.controls.end(), controls.begin());
        controls.back() = entry.output;
        return controls;
    }
    if (type == Instrument::Windpipe) {
        const auto& entry = fluteBank[index];
        Controls controls {};
        std::copy(entry.controls.begin(), entry.controls.end(), controls.begin());
        controls.back() = entry.output;
        return controls;
    }
    if (type == Instrument::BrassLabMini) {
        const auto& entry = brassBank[index];
        Controls controls {};
        std::copy(entry.controls.begin(), entry.controls.end(), controls.begin());
        controls.back() = entry.output;
        return controls;
    }
    const auto legacy = int(legacyPresetCount(type));
    if (index >= legacy && index < int(presetCount(type)))
        return expansionPreset(type, size_t(index - legacy));
    if (type == Instrument::Morph) {
        Controls controls {{
            0.f,.8f,.5f,.5f,0.f,0.f, .5f,0.f,.5f,.5f,0.f,0.f, 0.f,0.f,.3f,
            .035f,.23f,.72f,.25f, .84f,.06f,.5f,.03f,.23f,.6f,.25f,
            .125f,.4f,0.f, .125f,.27f,0.f, .125f,.27f,0.f,.78f
        }};
        for (const auto& [parameter, value] : morphBank[index].edits) controls[parameter] = value;
        return controls;
    }
    if (type == Instrument::Trappezoid || type == Instrument::TrappezoidFM) {
        const bool fm = usesPhaseModulation(type);
        const auto& entry = fm ? trapFmBank[index] : trapBank[index];
        auto controls = fm ? fmPreset(entry.base) : preset(entry.base);
        for (const auto& [parameter, value] : entry.edits) controls[parameter] = value;
        return controls;
    }
    if (type == Instrument::PhaseFM && index >= int(fmPresets.size())) {
        const auto& entry = phaseExpansion[size_t(index) - fmPresets.size()];
        auto controls = fmPreset(entry.base);
        for (const auto& [parameter, value] : entry.edits) controls[parameter] = value;
        return controls;
    }
    return usesPhaseModulation(type) ? fmPreset(index) : preset(index);
}

inline constexpr size_t outputControl = 35;

// Normalized insert settings shared with the Arranger mixer editor.
struct MixerInsert {
    int type = 0;
    float amount = .5f, mix = 1.f;
    int bypass = 0;
    std::array<float, 5> compressor {{.16f, 0.f, 0.f, .07f, .128f}};
    std::array<float, 20> eq {{.1533f,.5f,.4f,.3115f,.5f,.4f,.4683f,.5f,.4f,.6346f,.5f,.4f,.7901f,.5f,.4f,.9366f,.5f,.4f,0.f,0.f}};
    std::array<float, 3> time {{.5f, .5f, .5f}};
    std::array<float, 4> pitch {{0.f, 0.f, .82f, .5f}};
    std::array<float, 10> advanced {};
    bool operator==(const MixerInsert& rhs) const {
        return type == rhs.type && amount == rhs.amount && mix == rhs.mix && bypass == rhs.bypass &&
            compressor == rhs.compressor && eq == rhs.eq && time == rhs.time &&
            pitch == rhs.pitch && advanced == rhs.advanced;
    }
};
using MixerInserts = std::array<MixerInsert, 8>;

struct Assignment {
    Instrument type = Instrument::Triad3;
    int presetIndex = 0;
    uint32_t externalUid = 0;
    Controls controls = preset(0);
    triad3::Patch patch;
    MixerInserts mixerInserts {};
    std::shared_ptr<const opensampl_xland::Program> xland;
    void updatePatch() {
        for (size_t i = 0; i < patch.osc.size(); ++i) {
            const auto* v = controls.data() + 5 * i;
            patch.osc[i] = {triad3::Wave(waveIndex(v[0])), v[1], float(octave(v[2]) * 12),
                            (v[3] - .5f) * 100.f, .05f + .90f * v[4]};
        }
        const auto* p = controls.data();
        patch.fm = {};
        patch.wavetable = {};
        patch.brass = {};
        patch.flute = {};
        patch.bassDrum = {};
        patch.bell = {};
        patch.roomKeys = type == Instrument::RoomKeys;
        if (patch.roomKeys) {
            patch.hammer = p[0];
            patch.amp = {.004f, 1.8f, .05f, .05f + .65f * p[1] * p[1]};
            patch.gain = p[2] * .80f;
            return;
        }
        if (type == Instrument::Cathedral) {
            using namespace opensampl_cathedral;
            patch.bell = {&opensampl_wavetable::factoryBank(), &profiles[profileIndex(p[0])],
                p[1], ringSeconds(p[2]), p[3], p[4], p[5], p[6], p[7], p[8]};
            patch.osc[0].semitones = patch.osc[0].detuneCents = 0.f;
            patch.amp = {.0015f, .1f, 1.f, std::max(.06f, patch.bell.ring * (1.1f - .66f * p[5]))};
            patch.gain = .31f * p[outputControl];
            return;
        }
        if (type == Instrument::Windpipe) {
            using namespace opensampl_windpipe;
            patch.flute = {&opensampl_wavetable::factoryBank(), p[0], p[1], p[2],
                          p[6], vibratoRate(p[7]), 2.f * p[8] - 1.f,
                          p[9], p[10], p[11], lfoRate(p[12]), p[13], lfoTarget(p[14]),
                          p[15], p[16], p[17], p[18], p[19], p[20]};
            patch.osc[0].semitones = patch.osc[0].detuneCents = 0.f;
            patch.amp = {attack(p[3]), .14f, p[5], release(p[4])};
            patch.gain = p[outputControl] * .34f;
            return;
        }
        if (type == Instrument::BrassLabMini) {
            patch.brass = {&opensampl_wavetable::factoryBank(), p[0], p[1], p[2],
                opensampl_brasslab::attackSeconds(p[3]), opensampl_brasslab::releaseSeconds(p[4]), p[5]};
            patch.amp = {patch.brass.attack, .18f, .88f, patch.brass.release};
            patch.gain = p[outputControl] * .28f;
            return;
        }
        if (type == Instrument::Morph) {
            patch.wavetable.bank = &opensampl_wavetable::factoryBank();
            for (size_t i = 0; i < patch.wavetable.osc.size(); ++i) {
                const auto* v = p + i * 6;
                patch.wavetable.osc[i] = {v[0], v[1], v[5] * 70.f, opensampl_wavetable::unisonCount(v[4])};
                patch.osc[i].semitones = float(octave(v[2]) * 12);
                patch.osc[i].detuneCents = (v[3] - .5f) * 100.f;
            }
            patch.wavetable.sub = p[12];
            patch.wavetable.noise = p[13] * .45f;
            patch.osc[2].semitones = float(octave(p[14]) * 12);
            patch.osc[2].detuneCents = 0.f;
            if (isMorph808(type, presetIndex)) {
                patch.bassDrum = {true, .32f + 1.3f * p[21], std::max(.08f, time(p[16])), 1.62f * p[0]};
                patch.amp = {std::min(.035f, time(p[15])), .1f, 1.f, time(p[18])};
                patch.gain = .84f * p[outputControl];
                return;
            }
        }
        if (usesPhaseModulation(type)) {
            patch.osc[0] = {triad3::Wave::Sine, p[1], float(octave(p[2]) * 12), (p[3] - .5f) * 100.f, .5f};
            patch.fm = {true, p[0] >= .5f, p[4], {6.f * p[6], 6.f * p[11]},
                        {p[8], p[13]}, {1.5f * p[9], 1.5f * p[14]}};
            for (size_t i = 1; i < patch.osc.size(); ++i) {
                const auto* op = p + 5 * i;
                patch.osc[i] = {triad3::Wave::Sine, op[1], patch.osc[0].semitones + 12.f * std::log2(fmRatio(op[0])),
                                patch.osc[0].detuneCents + (op[2] - .5f) * 100.f, .5f};
            }
        }
        patch.amp = {time(p[15]), time(p[16]), p[17], time(p[18])};
        patch.cutoff = cutoff(p[19]);
        patch.resonance = p[20];
        patch.filterEnvAmount = (p[21] - .5f) * 2.f;
        patch.filter = {time(p[22]), time(p[23]), p[24], time(p[25])};
        for (size_t i = 0; i < patch.lfo.size(); ++i) {
            const auto* v = p + 26 + i * 3;
            patch.lfo[i] = {triad3::Wave(waveIndex(v[0])), rate(v[1]), v[2]};
        }
        patch.gain = p[outputControl] * .40f;
        patch.splitLfoTargets = true;
    }
};
}
