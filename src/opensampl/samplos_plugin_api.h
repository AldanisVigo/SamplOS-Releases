// SPDX-License-Identifier: MIT
#ifndef SAMPLOS_PLUGIN_API_H
#define SAMPLOS_PLUGIN_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SAMPLOS_EDITOR_API_V1 1u
#define SAMPLOS_EDITOR_QUERY_SYMBOL "SamplOS_QueryEditor"

struct AEffect;

// Coordinates use the host's 320x240 logical canvas. Colors are 0xAARRGGBB.
// The table and context may only be used during render. Text must be UTF-8.
typedef struct SamplOSGraphicsV1 {
    uint32_t size;
    void* context;
    void (*rectangle)(void*, float x, float y, float w, float h, float radius, uint32_t color);
    void (*ellipse)(void*, float x, float y, float w, float h, float stroke, uint32_t color);
    void (*line)(void*, float x1, float y1, float x2, float y2, float stroke, uint32_t color);
    void (*text)(void*, const char*, int32_t x, int32_t y, int32_t w, int32_t h, float height, uint32_t color);
    void (*clip)(void*, int32_t x, int32_t y, int32_t w, int32_t h);
    void (*restore_clip)(void*);
    // Optional tail. Check size before use. Pixels are row-major 0xAARRGGBB
    // with straight alpha. Data needs to remain valid only for this call.
    void (*bitmap)(void*, float x, float y, float w, float h,
                   const uint32_t* pixels, uint32_t width, uint32_t height);
} SamplOSGraphicsV1;

typedef struct SamplOSEditorFrameV1 {
    uint32_t size;
    uint32_t bypassed;
    float mix;
    float tempo;
    // Optional instrument data. Check size before reading these fields.
    // Bit n represents held MIDI note n. The range describes the mapped pads.
    uint32_t held_notes[4];
    uint32_t pad_low_note;
    uint32_t pad_high_note;
} SamplOSEditorFrameV1;

// Optional instrument frame tail. Levels describe rendered voice output,
// including note release. Zero represents silence.
typedef struct SamplOSInstrumentActivityV1 {
    SamplOSEditorFrameV1 base;
    uint8_t note_level[128];
} SamplOSInstrumentActivityV1;

enum {
    SAMPLOS_CONTROL_K1 = 1,
    SAMPLOS_CONTROL_K3,
    SAMPLOS_CONTROL_FADER,
    SAMPLOS_CONTROL_ENCODER,
    SAMPLOS_CONTROL_B2
};

typedef struct SamplOSControlEventV1 {
    uint32_t size;
    uint32_t control;
    uint32_t shift;
    uint32_t pressed;
    float value;
    int32_t delta;
} SamplOSControlEventV1;

typedef struct SamplOSEditorV1 {
    uint32_t size;
    uint32_t version;
    // The host owns the effect. The audio callback may run concurrently.
    void (*render)(struct AEffect*, const SamplOSGraphicsV1*, const SamplOSEditorFrameV1*);
    // Optional. Return nonzero to consume the event. The audio thread may run concurrently.
    uint32_t (*control)(struct AEffect*, const SamplOSControlEventV1*);
} SamplOSEditorV1;

// Export SamplOS_QueryEditor with this signature. Return NULL for unsupported
// versions. The descriptor and callbacks must live as long as the library.
typedef const SamplOSEditorV1* (*SamplOSQueryEditor)(uint32_t version);

#ifdef __cplusplus
}
#endif
#endif
