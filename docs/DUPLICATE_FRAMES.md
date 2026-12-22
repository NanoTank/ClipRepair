# Duplicate-frame analysis and command export

## CLI contract

`cliprepair analyze INPUT` selects `duplicate-frames` and automatically runs
matching plugins in dependency order. The default `--output plan` summarizes
evidence and any proposed selection. `--output json` preserves the full
analysis. `--output csv` writes A01 diagnostic rows, with a header and no
source binding. `--output command` exports a standalone FFmpeg shell script.
All modes default to stdout. Use `--output-file PATH` to publish a new file.
`--analysis-output PATH` also saves the full JSON with a plan, CSV, or command
from the same analysis. Report publication requires hard-link support.

`--plugin-directory PATH` selects a trusted directory in place of
`plugins/algorithms` beside the executable (`bin/plugins/algorithms` in the
default installation). `--algorithm ID` runs the named
plugin and its dependencies for diagnostics. Command export requires the
complete automatic Detection Chain. `--threads auto` uses the available
logical CPUs reported by FFmpeg, up to 64. Set `--threads N` to an integer
from 1 through 64. `analyze` also accepts `--threads 0` as a compatibility
alias for `auto`. The decoder uses up to 16 workers and leaves budget for ordered
frame processing. Independent reentrant batch algorithms share the full
budget after decoding. Exported commands use the analysis budget for FFmpeg.
Progress and wall-clock timings for source hashing, decode and measurement,
and cadence planning go to stderr.
`--raster-width` defaults to 320 and never upscales. The analysis limit is
524,289 decoded video frames. The decoder reads a local regular file through a
pinned file descriptor and disallows nested input opens.

| Parameter for `--parameter ALGORITHM.KEY=VALUE` | Default | Range |
| --- | ---: | --- |
| `nanotank.a01.block` | 8 | 1–256 pixels |
| `nanotank.a01.mean_limit` | 2 | 0–255 gray8 levels |
| `nanotank.a01.peak_limit` | 4 | 0–255 gray8 levels |
| `nanotank.a01.noise_cap` | 2 | 0–255 gray8 levels |
| `nanotank.a05.window` | 900 | 60–524,288 pairs |
| `nanotank.a05.max_period` | 32 | 2–128 frames |
| `nanotank.a05.seed` | 42 | 0–4,294,967,295 |
| `nanotank.a05.max_denominator` | 5000 | 32–20,000 |
| `nanotank.a05.full` | 0 | 0 for adaptive, 1 for full legacy discovery |

## Measurement, evidence, and report

P2 decodes the chosen video stream sequentially. The legacy P1 active-pixel
CRC plus byte comparison share that decode with A01. A01 reads the host's
area-scaled gray8 raster and computes block differences between adjacent
frames. The mean is weighted by pixel count and the peak threshold is
`peak_limit + min(p20, noise_cap)`. A candidate must satisfy both limits.
When reduced luma is identical but the active pixels differ, the host checks
the native samples. A difference of at most one native integer code value
per color or luma sample, with identical alpha, remains eligible for A01
candidate handling. Larger, unsupported, or unverified native changes veto
removal. The report records both outcomes through frame flags. This check
does not alter A01 statistics, candidate thresholds, or cadence discovery.

A05 normalizes each difference against the surrounding 17-pair geometric
baseline, with floor 0.003 and clipping to ±4 log levels. The legacy path
tries fixed periods and an alternating pattern with one extra repeat in an
odd period. Both use comparison index `i` and shifted remainder
`(i - phase) mod period`. Fixed cadence predicts a repeat at remainder zero.
Alternation predicts one at even remainders. The fallback uses a Hann window,
8× zero-padded radix-2 FFT and up to five spectral peaks and their aliases to
propose reduced ratios. It also tests short ratios through period 32. For a
general model, repeat prediction is `(i * kept + phase) mod period >= kept`.
Circular residue sums score exact integer phases. The algorithm reports
runner-up ratios and the gap to the second-best phase.

Libav may read or decode a short prefix while probing stream metadata.
Discovery uses a deterministic draw from each timeline third followed by
shuffled remaining windows. Full comparison measurement is already available
from the one decode. Full-window validation is required for a global claim.
Correlation thresholds are 0.70 for discovery, 0.55 for supporting windows,
and −0.35 for contradicting windows. The legacy score margin threshold is
0.12. The general ratio margin threshold is 0.10 against alternatives
disagreeing on at least 5% of labels. A gap below 0.01 between the top two
ratios or same-ratio phases requires review. Correlation is an experimental
score. Static or otherwise uninformative windows contribute no validation
vote. Mixed or unresolved cadence blocks export.

The `cliprepair.duplicate-frames-analysis` schema version 1 records the
SHA-256 of every source byte, the file length, video stream and timing,
frame and pair arrays, algorithm versions and effective settings, discovery
and validation coverage, competing models, and the complete planner
decision partition when available. `frame_columns` and `pair_columns` define
the compact row fields. Frame indices are absolute zero-based presentation
indices. Pair i compares frames i-1 and i. Validation windows are half-open
comparison intervals. Flag meanings are defined in the [ABI contract](PLUGIN_ABI.md).
Source paths are omitted. Reports, CSVs, source digests, and generated scripts
from private media belong in local storage. The [V1 repair workflow](REPAIR.md) imports complete analysis reports and
performs approved execution separately from standalone export.

## Planner and command safeguards

The conservative plan keeps frame zero, retains off-model candidates and
strong conflicts, and checks the exact sorted keep/remove partition. The
planner records a unique adjacent swap only when the isolated conflict
and neighbor satisfy the reference contrast test. It keeps leading strong
transitions and records optional short terminal padding separately.
Unresolved conflicts, corrections, trailing ambiguity, near-tied ratios or
phases, and uninformative windows require review. The exported script has no
switch to override them.

CFR verification checks each decoded PTS relative to the first decoded
frame against the source rational rate, within one source tick and with no
accumulated drift. It also checks the decoded endpoint. The plan reports
`verified_cfr` and `zero_origin` separately. Export requires both, since
rebuilding video PTS from zero would otherwise discard its original start
offset and could change alignment with copied audio. If both reported rates satisfy the evidence, they must agree
exactly. Coarse container timestamp grids can limit historical rate
identification. The output rate equals input rate times `kept/period` in
reduced rational form. The predicted output endpoint must be within one
output-frame period of the source interval. The bound accounts for an
integer selection at an arbitrary frame boundary. It applies to the sample
too. Full output preserves compatible PCM timestamps, using a one-source-tick
packet-grid tolerance before Matroska's millisecond timestamp rounding.

```sh
cliprepair analyze INPUT --output command --output-file candidate.sh \
    --analysis-output analysis.json --sample-output sample.mkv --full-output full.mkv
sh -n candidate.sh
sh candidate.sh sample --approve
sh candidate.sh full --approve
```

The example requires a supported plan and compatible streams. Review the
analysis and script before approval. The script includes the exact source
identity, selection, destination, encoding settings and mode. It checks the
source SHA-256, byte length, and file stability before encoding and again
before publication. The middle sample defaults to 20 seconds
(`--sample-seconds 1–86400`), clamps to the available frames and omits audio.
It decodes the prefix from frame zero and trims in the filtergraph before
applying the local indices of the global plan, so seeking adds no phase or
preroll uncertainty. The full command uses the same selection. Both rebuild
PTS as whole ticks of the output frame period before FFmpeg's output CFR
handling, without asking the encoder to infer frame selection. Filter scripts
keep long plans out of argument lists. The standalone script requires
FFmpeg, a POSIX shell and GNU file utilities in `/usr/bin` or `/bin`.

The default `--command-scope both` emits sample and full commands.
`--command-scope sample` permits silent sample export where audio would
block full export. Default candidates are `cliprepair-sample.mkv` and
`cliprepair-full.mkv`. Video is losslessly encoded to FFV1 without pixel
format conversion. Full output maps all compatible PCM audio streams as
packet copies. AAC and other unchecked audio formats block FFV1/MKV full
export. HDR, detected video format changes, additional video or data,
subtitles, attachments, chapters and unsupported stream metadata block
export. Candidates are staged in a private directory and published using
an atomic no-clobber hard link. Any file at a candidate destination,
including a symlink, blocks publication.

After creating a candidate, compare the decoded frame count and hashes
against the exact retained source indices. Check presentation timestamps,
rational frame rate, duration, stream metadata, and the packet contents and
timing of any copied audio. Check the targeted cadence and visually review
the result, including A/V sync where audio is present. The separate [V1 repair workflow](REPAIR.md) performs integrated output
audit for approved saved-plan execution and derivative transfer.

## P2 acceptance

Run the Release build and CTest commands in the [README](../README.md).
The numeric test ports the A01, A05 and planner cases and compares the
fixed-period score and margin against the Python reference with absolute
tolerance `1e-10`. The integration test generates independent labeled
media, compares sample and full decoded SHA-256 sequences against the
selected input frames, and checks rational timestamps and two copied PCM
streams. It covers near-tied rational hypotheses, VFR, clean input, severe
compression, incompatible AAC, loader failures and independent module builds.

For a local real-video review, run `analyze --output json` on a known positive
and negative clip and inspect the coverage, model, competing ratios, and plan.
Review the conservative partition before considering a sample or full
candidate. Use new paths for every generated file. Run performance tests
when the workstation is idle.
