# Algorithm plugin ABI 1

The LGPL-3.0-or-later [C header](../include/cliprepair/plugin.h) is the complete
binary interface for Linux plugins compiled for the host's architecture and
native alignment. Build a C or C++ shared object with the header alone.
The release installs the header as `include/cliprepair/plugin.h` and ships
the A01 and A05 shared objects under `bin/plugins/algorithms` by default.
Runtime dependencies must be independent of the GPL host. The only required
export is `cliprepair_algorithm_query`. Return null for an unsupported ABI or
a provider prefix smaller than required. The host checks both version and
descriptor size before reading the rest of the descriptor. Algorithm versions,
data-key versions, and the analysis JSON schema evolve independently.

The descriptor, including all strings and arrays, is immutable for the
lifetime of the loaded object. IDs, group IDs and data keys use ASCII letters,
digits, dots, underscores or hyphens. Dependencies are resolved by key, version,
and type. Each declared output has one producer. Unknown keys return
`CR_UNKNOWN_KEY`. Known data unavailable in the current phase or range return
`CR_MISSING`. A known key with the wrong type or version, an overflowing range,
or invalid arguments return `CR_INVALID`. A zero-length range at the end of an
available array is valid. Required inputs must be available before a batch task
runs. Optional inputs may be absent. Stream plugins must handle unavailable
history at the start; the current host supports one previous frame and no
lookahead.

The provider and all read-only blocks, including raster pointers, are borrowed
for the duration of a callback. A plugin must copy anything it wants to keep.
Publish copies trivially copyable records before returning and appends them
in order. Empty publication declares an available empty array. A plugin owns
its instance from successful create through destroy, including on host failure.
If create fails, the plugin must free any partial instance. No allocator
ownership, STL objects, file handles or exceptions cross the ABI. A plugin may
supply an error string during a callback. The host copies it. Callbacks return
`CR_FAILED` for unexpected execution failures.

Stream process receives the absolute decoded presentation index. Batch process
receives the total frame count, after the stream stages and all its declared
dependencies finish. A stream plugin sees source and raster records at
absolute frame offsets. A batch sees completed immutable arrays. The host
does not call an instance concurrently. Reentrant instances on independent
batch tasks can run concurrently with separate callback contexts.
A plugin must declare its state, reentrancy, temporal context and maximum
internal thread count. Its process must return before using borrowed data on
any worker thread; provider calls belong to the invoking thread.

Parameters use `CR_U32` or `CR_F64`, with finite inclusive bounds and a
default. Request a parameter with the declared type. Boolean parameters use
integer 0 or 1. The loader accepts trusted code only, from the executable's
designated directory or an explicit operator-supplied directory. Reports
cannot select filesystem paths or configure dynamic loading.

## Data keys, version 1

| Key | Type and indexing |
| --- | --- |
| `source.video` | One `cr_source_v1`. Includes both the absolute stream index and the container stream ID. Zero numerator/denominator expresses an unavailable rate or aspect ratio. Color and pixel-format names use FFmpeg's textual vocabulary. Chroma shifts express log2 subsampling. |
| `source.frame` | `cr_frame_v1` indexed from frame 0, with flags indicating validity. PTS and duration are stream ticks. The exact-pair flag denotes P1 active-pixel CRC plus verification. |
| `source.luma.area.gray8` | `cr_raster_v1` for current and previous decoded frame. Full-range gray8, swscale area resize at a maximum width of 320 by default, nearest integer proportional height, no upscaling or automatic rotation. Row stride is bytes. |
| `nanotank.a01.pair` | `cr_pair_v1` at offset i-1 for comparison i with i-1. Fields use gray8 levels except the changed fraction and flags. Invalid rows preserve indexing. Quantiles use floor(q * (block count - 1)). |
| `nanotank.a05.cadence` | One `cr_cadence_v1` with numerical evidence and status. Kind 0 means no hypothesis. |
| `nanotank.a05.validation` | `cr_window_v1` in chronological order, half-open comparison intervals. Uninformative windows have no usable score. |
| `nanotank.a05.discovery` | Zero-based validation-window numbers in selection order, as `CR_U32`. |
| `nanotank.a05.alternative` | Ranked `cr_alternative_v1` records with correlation and fraction of differing decisions. |
| `nanotank.a05.history` | `cr_cadence_v1` records of qualifying legacy discovery attempts, in discovery order. |

For an unchanged reduced luma raster with non-identical active samples,
`CR_NATIVE_UNIT_VARIATION` reports a verified bound of one native integer
code value per non-alpha sample with identical alpha. `CR_COLOR_MOTION`
reports a larger or unverified difference in this case and vetoes removal.
Consumers should ignore unknown frame flag bits.

Additional plugins can publish their own versioned numeric arrays without
changing the host. A data-key version retains its type, indexing and units.
Raster or frame records are host-owned input types only. Unknown or invalid
measurements cannot authorize frame removal.
