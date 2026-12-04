// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <array>
#include <cstddef>

namespace opensampl_fx {
// Canonical pad insert IDs. These IDs must not be confused with the legacy
// arranger slot IDs while the DSP migration is in progress.
enum class Effect : int {
    Empty=0, Drive, LowPass, TiltEq, Compressor, Saturation, Transient,
    Bitcrush, StereoWidth, Tremolo, HighPass, Limiter, AutoPan,
    Reverb, Delay, Eq6, Gate, DeEsser, PitchCorrection, Flanger, Chorus, Phaser, VocalDelay, Multiband, Tape
};
inline constexpr std::array<const char*,25> effectNames {{
    "EMPTY", "DRIVE", "LOW PASS", "TILT EQ", "COMPRESSOR", "SATURATION",
    "TRANSIENT", "BITCRUSH", "STEREO WIDTH", "TREMOLO", "HIGH PASS",
    "LIMITER", "AUTO PAN", "REVERB", "DELAY", "EQ 6", "GATE", "DE-ESS", "PITCH CORRECT",
    "FLANGER", "CHORUS", "PHASER", "VOCAL DELAY", "MULTIBAND COMP", "TAPE"
}};
// Explicit translation from legacy arranger IDs, preventing accidental
// reinterpretation of saved IDs as canonical pad effect IDs.
inline constexpr int arrangerPitchEffect = 10;
inline constexpr int arrangerFlangerEffect = 11;
inline constexpr int arrangerChorusEffect = 12;
inline constexpr int arrangerPhaserEffect = 13;
inline constexpr int arrangerTremoloEffect = 14;
inline constexpr int arrangerBitcrusherEffect = 15;
inline constexpr int arrangerTransientEffect = 16;
inline constexpr int arrangerVocalDelayEffect = 17;
inline constexpr int arrangerMultibandEffect = 18;
inline constexpr int arrangerTapeEffect = 19;
inline constexpr int arrangerAmpEffect = 20;
inline constexpr int arrangerRotaryEffect = 21;
inline constexpr int arrangerUtilityEffect = 22;
inline constexpr int arrangerExpanderEffect = 23;
inline constexpr int arrangerNotchEffect = 24;
inline constexpr int arrangerBandPassEffect = 25;
inline constexpr int arrangerAutoFilterEffect = 26;
inline constexpr int arrangerRingModEffect = 27;
inline constexpr int arrangerVibratoEffect = 28;
inline constexpr int arrangerDoublerEffect = 29;
inline constexpr int arrangerVolumeShapeEffect = 30;
inline constexpr int arrangerPingPongEffect = 31;
inline constexpr int arrangerPitchShiftEffect = 32;
inline constexpr int arrangerHarmonizerEffect = 33;
inline constexpr int arrangerBeatRepeatEffect = 34;
inline constexpr int arrangerConvolutionEffect = 35;
inline constexpr int arrangerSidechainEffect = 36;
inline constexpr int arrangerNoiseSuppressorEffect = 37;
inline constexpr int arrangerSpringReverbEffect = 38;
inline constexpr std::array<Effect,39> legacyArrangerToCanonical {{
    Effect::Empty, Effect::HighPass, Effect::Compressor,
    Effect::Saturation, Effect::Gate, Effect::DeEsser,
    Effect::Delay, Effect::Reverb, Effect::Limiter, Effect::Eq6, Effect::PitchCorrection, Effect::Flanger, Effect::Chorus, Effect::Phaser,
    Effect::Tremolo, Effect::Bitcrush, Effect::Transient, Effect::VocalDelay, Effect::Multiband, Effect::Tape, Effect::Drive, Effect::Tremolo, Effect::StereoWidth, Effect::Gate,
    Effect::Eq6, Effect::Eq6, Effect::LowPass, Effect::Tremolo, Effect::Chorus, Effect::Chorus, Effect::Tremolo, Effect::Delay, Effect::PitchCorrection, Effect::PitchCorrection, Effect::Delay, Effect::Reverb, Effect::Compressor, Effect::Gate, Effect::Reverb
}};
inline constexpr std::array<const char*,legacyArrangerToCanonical.size()> legacyArrangerNames {{
    "EMPTY", "HIGH PASS", "COMP", "SAT", "GATE", "DE-ESS",
    "DELAY", "REVERB", "LIMITER", "EQ 6", "PITCH CORRECT", "FLANGER", "CHORUS", "PHASER",
    "TREMOLO", "BITCRUSHER", "TRANSIENT", "VOCAL DELAY", "MULTIBAND COMP", "TAPE", "AMP SIM", "ROTARY SPEAKER",
    "UTILITY", "EXPANDER", "NOTCH", "BAND PASS", "AUTO FILTER", "RING MOD", "VIBRATO", "DOUBLER", "VOLUME SHAPER",
    "PING-PONG DELAY", "PITCH SHIFTER", "HARMONIZER", "BEAT REPEAT", "CONVOLUTION", "SIDECHAIN COMP", "NOISE SUPPRESSOR", "SPRING REVERB"
}};
inline constexpr bool legacyHasCanonicalEquivalent(int legacyId) noexcept {
    return legacyId >= 0 && legacyId < int(legacyArrangerToCanonical.size())
        ;
}
} // namespace opensampl_fx
