// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <cstddef>

namespace opensampl_instruments::factory_design {

struct Voice {
    const char* name;
    float tableA, tableB, blend, fine, sub, noise;
    float color, resonance, movement;
};

// Sources cover the entire table, from clean sine and triangle to narrow pulse
// and inharmonic blends. Octave layering and movement are set per playing style.
inline constexpr Voice voices[] {
    {"Velvet",     .02f,.23f,.14f,.49f,.48f,.01f, .38f,.06f,.12f},
    {"Concrete",   .22f,.95f,.30f,.53f,.56f,.02f, .54f,.19f,.34f},
    {"Copper",     .53f,.31f,.28f,.45f,.31f,.01f, .62f,.22f,.25f},
    {"Ice",        .04f,.99f,.40f,.63f,.05f,.01f, .82f,.08f,.17f},
    {"Shortwave",  .77f,.03f,.20f,.49f,.27f,.13f, .59f,.36f,.38f},
    {"Basement",   .09f,.37f,.19f,.50f,.65f,.02f, .32f,.09f,.11f},
    {"Paper",      .69f,.20f,.36f,.46f,.09f,.07f, .48f,.12f,.21f},
    {"Floodlight", .51f,.58f,.67f,.66f,.17f,.02f, .75f,.15f,.45f},
    {"Shimmer",    .92f,.16f,.47f,.37f,.04f,.04f, .86f,.16f,.57f},
    {"Tungsten",   .82f,.49f,.52f,.56f,.28f,.04f, .66f,.30f,.36f},
    {"Ember",      .33f,.56f,.34f,.58f,.30f,.03f, .45f,.11f,.26f},
    {"Fog",        .18f,.91f,.45f,.42f,.08f,.20f, .40f,.05f,.49f},
    {"Carbon",     .94f,.76f,.53f,.52f,.44f,.03f, .57f,.51f,.66f},
    {"Porcelain",  .15f,.41f,.31f,.60f,.02f,.015f,.70f,.17f,.16f},
    {"Circuit",    .64f,.71f,.44f,.49f,.37f,.01f, .62f,.42f,.60f},
    {"Arcade",     .73f,.75f,.55f,.51f,.16f,.01f, .76f,.13f,.31f},
    {"Ash",        .48f,.94f,.45f,.47f,.29f,.24f, .35f,.39f,.54f},
    {"Neon",       .62f,.85f,.58f,.72f,.13f,.03f, .80f,.29f,.59f},
    {"Rubber",     .40f,.27f,.42f,.56f,.39f,.015f,.46f,.43f,.41f},
    {"Hollow",     .28f,.63f,.38f,.38f,.16f,.08f, .55f,.28f,.47f},
    {"Airlock",    .05f,.65f,.48f,.33f,.00f,.29f, .63f,.46f,.71f},
    {"Obsidian",   .97f,.50f,.31f,.58f,.54f,.07f, .36f,.48f,.62f},
    {"Ivory",      .14f,.34f,.27f,.52f,.07f,.025f,.64f,.07f,.14f},
    {"Quicksilver",    .55f,.95f,.49f,.41f,.22f,.04f, .71f,.25f,.75f}
};

struct Style {
    const char* name;
    const char* category;
    float octaveA, octaveB, unison, spread, sub, noise;
    std::array<float, 4> amp;
    float cutoff, contour, filterDecay, vibrato, sweep, scan, output;
};

inline constexpr Style styles[] {
    {"808", "Bass", .3f,.3f,0.f,0.f,.80f,.05f,
     {.012f,.61f,.44f,.12f}, .39f,.61f,.16f,.00f,.00f,.00f,.88f},
    {"Growl", "Bass", .3f,.5f,0.f,0.f,.61f,.25f,
     {.035f,.31f,.84f,.17f}, .52f,.73f,.32f,.00f,.44f,.65f,.71f},
    {"Lead", "Lead", .5f,.7f,.50f,.29f,.08f,.13f,
     {.055f,.31f,.79f,.23f}, .74f,.58f,.34f,.11f,.07f,.19f,.63f},
    {"Keys", "Keys", .5f,.7f,0.f,0.f,.12f,.22f,
     {.024f,.47f,.32f,.31f}, .59f,.67f,.31f,.025f,.08f,.10f,.74f},
    {"Pluck", "Pluck", .5f,.5f,0.f,0.f,.18f,.32f,
     {.008f,.23f,.01f,.19f}, .48f,.88f,.16f,.00f,.00f,.12f,.79f},
    {"Bell", "Bell", .5f,.9f,0.f,0.f,.00f,.14f,
     {.013f,.49f,.00f,.45f}, .85f,.54f,.29f,.00f,.00f,.06f,.77f},
    {"Pad", "Pad", .5f,.5f,.75f,.34f,.09f,.72f,
     {.49f,.52f,.81f,.68f}, .58f,.64f,.53f,.042f,.32f,.43f,.70f},
    {"Motion", "Motion", .5f,.7f,.25f,.21f,.14f,.92f,
     {.18f,.42f,.62f,.49f}, .60f,.55f,.41f,.07f,.72f,.76f,.68f}
};

inline constexpr size_t voicesPerStyle = std::size(voices);
inline constexpr size_t morphCount = voicesPerStyle * std::size(styles);
inline constexpr size_t synthCount = voicesPerStyle;

} // namespace opensampl_instruments::factory_design
