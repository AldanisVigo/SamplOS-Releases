// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

namespace opensampl_project {

// Hardware-friendly project naming library: category -> preset, no typing required.
struct ProjectPresetCategory { const char* label; const char* const* names; int count; };
inline constexpr const char* projectDrums[] = {"Drums","Drum Kit","Drum Loop","Breakbeat","Kick","Snare","Clap","Rim","Hi-Hat","Open Hat","Closed Hat","Percussion","Shaker","Tambourine","Cymbal","Crash","Ride","Tom","Fill"};
inline constexpr const char* projectBass[] = {"Bass","808","Sub Bass","Reese Bass","Synth Bass","Electric Bass","Acoustic Bass","Bassline","Bass Loop"};
inline constexpr const char* projectKeys[] = {"Keys","Piano","Grand Piano","Upright Piano","Electric Piano","Rhodes","Wurlitzer","Organ","Clavinet","Harpsichord"};
inline constexpr const char* projectSynths[] = {"Synth","Lead","Pluck","Pad","Arp","Sequence","Analog Synth","Digital Synth","Bell","Chime","Texture"};
inline constexpr const char* projectGuitars[] = {"Guitar","Acoustic Guitar","Electric Guitar","Clean Guitar","Distorted Guitar","Guitar Lead","Guitar Rhythm","Guitar Loop"};
inline constexpr const char* projectOrchestral[] = {"Strings","Violin","Viola","Cello","Fiddle","Harp","Brass","Trumpet","Trombone","Saxophone","Flute","Clarinet","Orchestra"};
inline constexpr const char* projectVocals[] = {"Vocals","Lead Vocal","Backing Vocal","Harmony","Adlibs","Vocal Chop","Vocal Sample","Hook","Chorus","Verse","Rap","Spoken Word"};
inline constexpr const char* projectSamples[] = {"Sample","Sample Chop","Sample Loop","Vinyl Sample","Soul Sample","Jazz Sample","One Shot","Phrase","Resample","Stem"};
inline constexpr const char* projectEffects[] = {"FX","Sweep","Riser","Downlifter","Impact","Transition","Reverse","Noise","Ambience","Atmosphere","Foley","Scratch"};
inline constexpr const char* projectSections[] = {"Intro","Verse","Pre-Chorus","Chorus","Hook","Bridge","Breakdown","Drop","Build Up","Outro","Interlude"};
inline constexpr const char* projectProduction[] = {"Melody","Chords","Progression","Counter Melody","Layer","Rhythm","Groove","Pattern","Sequence","Loop","Idea","Sketch"};
inline constexpr const char* projectMixing[] = {"Mix","Master","Drum Bus","Vocal Bus","Instrument Bus","Parallel","Send","Return","Reference","Print"};
inline constexpr const char* projectGenres[] = {"Hip-Hop","Boom Bap","Trap","R&B","Neo Soul","Drill","Lo-Fi","Jazz","Blues","Funk","Soul","House","Techno","EDM","Reggae","Dancehall"};
inline constexpr const char* projectGeneral[] = {"Main","Alternate","Variation","Take","Demo","Draft","Final","Version","Edit","Remix","Instrumental","Acapella"};
#define PROJECT_CATEGORY(label, array) {label, array, int(sizeof(array)/sizeof(array[0]))}
inline constexpr ProjectPresetCategory projectPresetCategories[] = {
    PROJECT_CATEGORY("DRUMS",projectDrums),PROJECT_CATEGORY("BASS",projectBass),PROJECT_CATEGORY("KEYS",projectKeys),
    PROJECT_CATEGORY("SYNTHS",projectSynths),PROJECT_CATEGORY("GUITARS",projectGuitars),PROJECT_CATEGORY("ORCHESTRAL",projectOrchestral),
    PROJECT_CATEGORY("VOCALS",projectVocals),PROJECT_CATEGORY("SAMPLES",projectSamples),PROJECT_CATEGORY("FX",projectEffects),
    PROJECT_CATEGORY("SECTIONS",projectSections),PROJECT_CATEGORY("PRODUCTION",projectProduction),PROJECT_CATEGORY("MIXING",projectMixing),
    PROJECT_CATEGORY("GENRES",projectGenres),PROJECT_CATEGORY("GENERAL",projectGeneral)
};
#undef PROJECT_CATEGORY
inline constexpr int projectPresetCategoryCount = int(sizeof(projectPresetCategories)/sizeof(projectPresetCategories[0]));

} // namespace opensampl_project
