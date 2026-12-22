/* SPDX-FileCopyrightText: 2026 NanoTank
 * SPDX-License-Identifier: LGPL-3.0-or-later
 */
#ifndef CLIPREPAIR_PLUGIN_H
#define CLIPREPAIR_PLUGIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CR_ABI_V1 1u
#define CR_EXPORT __attribute__((visibility("default")))

typedef int32_t cr_status;
enum { CR_OK, CR_MISSING, CR_UNKNOWN_KEY, CR_INVALID, CR_FAILED };
enum { CR_U8 = 1, CR_U32, CR_F64, CR_SOURCE, CR_FRAME, CR_RASTER, CR_PAIR,
       CR_CADENCE, CR_WINDOW, CR_ALTERNATIVE };
enum { CR_STREAM = 1, CR_BATCH = 2 };
enum { CR_REENTRANT = 1, CR_STATEFUL = 2 };
enum { CR_FIXED = 1, CR_ALTERNATING, CR_RATIONAL };
enum { CR_UNINFORMATIVE, CR_SUPPORTS, CR_UNRESOLVED, CR_CONTRADICTS };

#define CR_KEY_SOURCE "source.video"
#define CR_KEY_FRAME "source.frame"
#define CR_KEY_RASTER "source.luma.area.gray8"
#define CR_KEY_PAIR "nanotank.a01.pair"
#define CR_KEY_CADENCE "nanotank.a05.cadence"
#define CR_KEY_VALIDATION "nanotank.a05.validation"
#define CR_KEY_DISCOVERY "nanotank.a05.discovery"
#define CR_KEY_ALTERNATIVE "nanotank.a05.alternative"
#define CR_KEY_HISTORY "nanotank.a05.history"

typedef struct { int32_t numerator, denominator; } cr_ratio;
typedef struct {
    cr_ratio time_base, nominal_rate, average_rate, sample_aspect_ratio;
    int32_t stream_index, stream_id, width, height, depth, chroma_x_shift, chroma_y_shift;
    uint32_t hdr, disposition;
    char container[64], codec[32], pixel_format[32], color_range[24], color_space[24],
         color_primaries[24], color_transfer[24], chroma_location[24];
} cr_source_v1;

enum { CR_HAS_PTS = 1, CR_HAS_DURATION = 2, CR_EXACT_PAIR = 4,
       CR_DECODE_WARNING = 8, CR_LAYOUT_CHANGE = 16, CR_INTERLACED = 32,
       CR_COLOR_MOTION = 64, CR_TIMESTAMP_CONFLICT = 128, CR_NATIVE_UNIT_VARIATION = 256 };
typedef struct {
    uint64_t index;
    int64_t pts, duration;
    uint32_t flags, reserved;
} cr_frame_v1;

typedef struct {
    uint64_t index;
    const uint8_t* pixels;
    uint32_t width, height, stride, reserved;
} cr_raster_v1;

typedef struct {
    uint64_t index;
    double mean, p20, p50, p90, p99, peak, excess, changed_fraction;
    uint32_t candidate, valid;
} cr_pair_v1;

typedef struct { uint32_t kind, period, kept, phase; } cr_model_v1;
/* Requires a validated model with a positive period and phase < period. */
static inline uint32_t cr_model_duplicates(cr_model_v1 model, uint64_t index)
{
    const uint64_t residue = index % model.period;
    if (model.kind == CR_RATIONAL)
        return (residue * model.kept + model.phase) % model.period >= model.kept;
    const uint64_t shifted = (residue + model.period - model.phase) % model.period;
    return model.kind == CR_FIXED ? shifted == 0 : shifted % 2 == 0;
}
typedef struct {
    cr_model_v1 model;
    double score, margin, exact_margin, phase_margin;
    uint32_t supported, rational_search, ratio_ambiguous, phase_ambiguous, candidate_ratios, reserved;
} cr_cadence_v1;
typedef struct {
    uint64_t first, end;
    double score;
    uint32_t status, reserved;
} cr_window_v1;
typedef struct {
    cr_model_v1 model;
    double score, disagreement;
} cr_alternative_v1;

/* Inclusive first record and record count. CR_ALL requests the available suffix. */
#define CR_ALL UINT64_MAX
typedef struct { const void* data; uint64_t count; } cr_block;
typedef struct {
    const char* key;
    uint32_t version, type, optional;
} cr_data_spec;
typedef struct {
    const char* key;
    uint32_t type;
    double default_value, minimum, maximum;
    const char* description;
} cr_parameter;
typedef struct {
    uint32_t size, abi_version;
    void* context;
    cr_status (*get)(void*, const char*, uint32_t, uint32_t, uint64_t, uint64_t, cr_block*);
    cr_status (*publish)(void*, const char*, uint32_t, uint32_t, const void*, uint64_t);
    cr_status (*parameter)(void*, const char*, uint32_t, double*);
    void (*error)(void*, const char*);
} cr_provider_v1;

typedef struct {
    uint32_t size, abi_version;
    const char *id, *name, *version, *author, *description;
    const char* const* groups;
    uint32_t group_count, stage, flags;
    int32_t priority;
    uint32_t previous_frames, next_frames, internal_threads;
    const cr_data_spec *inputs, *outputs;
    uint32_t input_count, output_count;
    const cr_parameter* parameters;
    uint32_t parameter_count;
    cr_status (*create)(const cr_provider_v1*, void**);
    cr_status (*process)(void*, const cr_provider_v1*, uint64_t);
    void (*destroy)(void*);
} cr_plugin_v1;

typedef const cr_plugin_v1* (*cr_query_fn)(uint32_t abi_version, uint32_t provider_size);
CR_EXPORT const cr_plugin_v1* cliprepair_algorithm_query(uint32_t abi_version, uint32_t provider_size);

#ifdef __cplusplus
}
#endif
#endif
