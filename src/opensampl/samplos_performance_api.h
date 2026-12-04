// SPDX-License-Identifier: MIT
#ifndef SAMPLOS_PERFORMANCE_API_H
#define SAMPLOS_PERFORMANCE_API_H

#include <stdint.h>
#include "opensampl/samplos_plugin_api.h"

#ifdef __cplusplus
extern "C" {
#endif

struct AEffect;
#define SAMPLOS_PERFORMANCE_API_V1 1u
#define SAMPLOS_PERFORMANCE_QUERY_SYMBOL "SamplOS_QueryPerformance"

enum {
    SAMPLOS_PERF_PAD = 1,
    SAMPLOS_PERF_SAMPLE_RECORD,
    SAMPLOS_PERF_ENCODER_PRESS,
    SAMPLOS_PERF_ERASE,
    SAMPLOS_PERF_K2,
    SAMPLOS_PERF_FOCUS_LOST,
    SAMPLOS_PERF_FOCUS_OPEN,
    SAMPLOS_PERF_MINUS,
    SAMPLOS_PERF_PLUS
};

typedef struct SamplOSPerformanceEventV1 {
    uint32_t size;
    uint32_t control;
    uint32_t pressed;
    uint32_t shift;
    uint32_t pad; // Physical pad index, 0-15.
    float value; // Normalized absolute control or pad velocity.
} SamplOSPerformanceEventV1;

typedef struct SamplOSPerformanceV1 {
    uint32_t size;
    uint32_t version;
    // Called on the editor thread for the focused instance. Return 1 to consume.
    // Focus lost releases held pads; no effect instance may outlive its host handle.
    uint32_t (*event)(struct AEffect*, const SamplOSPerformanceEventV1*);
} SamplOSPerformanceV1;

typedef const SamplOSPerformanceV1* (*SamplOSQueryPerformance)(uint32_t version);

// audioMasterVendorSpecific, index SAMPLOS_ARRANGEMENT_QUERY, value = struct size.
#define SAMPLOS_ARRANGEMENT_QUERY 0x53414732u
#define SAMPLOS_ARRANGEMENT_API_V2 2u
#define SAMPLOS_MAX_PERFORMANCE_CHUNK_BYTES (512u * 1024u)

typedef struct SamplOSArrangementV2 {
    uint32_t size, version;
    uint32_t ticks_per_quarter, valid;
    int64_t end_tick;     // End of the last occupied bar.
    int64_t cursor_tick;  // Arranger edit position when transport is stopped.
} SamplOSArrangementV2;

// V1 editor argument with a size-checked optional tail.
typedef struct SamplOSArrangementFrameV2 {
    SamplOSEditorFrameV1 base;
    SamplOSArrangementV2 arrangement;
    int64_t playhead_tick;
    uint32_t playing;
} SamplOSArrangementFrameV2;

#ifdef __cplusplus
}
#endif
#endif
