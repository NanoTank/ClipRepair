# Saved-plan repair and independent audit

The V1 repair workflow consumes a complete ClipRepair duplicate-frame
analysis JSON and an explicitly approved local binding. The repair command
validates the saved evidence, reconstructs the conservative selection from
that evidence, and compares its decisions against the saved plan. It does
not rerun input cadence discovery. Exact-source repair is the default.
P2 standalone sample and full-clip export remains available.

## Exact-source workflow

```sh
cliprepair analyze input.mp4 --output json --output-file analysis.json
cliprepair repair input.mp4 --analysis-file analysis.json \
  --destination repaired.mp4 --encoder h264 --binding-file repair.binding.json
cliprepair repair input.mp4 --analysis-file analysis.json \
  --destination repaired.mp4 --encoder h264 --binding-file repair.binding.json \
  --action execute --approval APPROVED_BINDING_SHA256
cliprepair repair input.mp4 --analysis-file analysis.json \
  --destination repaired.mp4 --encoder h264 --binding-file repair.binding.json \
  --action validate --approval APPROVED_BINDING_SHA256
```

Preparation displays the plan and the SHA-256 of the binding. Use
`--output json` for the canonical binding on stdout with its digest on
stderr. Read the plan and binding before using the digest as approval.
`--output command` shows encoder arguments with staging placeholders.
Execution constructs its own arguments and filter from validated data.
`--output interactive` requires a terminal and a new binding destination.
It offers execute, modify the saved variant, export the argument preview,
and cancel. Modifying the variant or review note produces a new binding.

Use the same options for preparation, execution and validation. The binding
includes the original report SHA-256, recipe digest, source and target
identities, target timeline digest, verification level, destination,
selection, encoding settings and review justification. A change to a bound
value requires fresh approval. A byte-identical renamed source is accepted
in exact mode. A source change, missing digest, partial report, invalid
partition or contrary evidence stops the workflow. Analysis, binding and
audit data are local and may contain private metadata.

The default variant is `conservative`. `--variant trim-terminal` selects
the saved padding alternative if it removes a valid suffix of retained
frames within the endpoint tolerance. `--review-note` is optional, including
for review-required findings. A near-tied ratio still requires `--confirm-rate N/D`
matching the proposed output rate. A near-tied phase requires
`--confirm-phase INDEX` matching the proposed phase. Choosing a different
cadence requires a new analysis with sufficient evidence.
Unresolved frame conflicts and unsupported global hypotheses block execution
regardless of approval or justification. The desktop frontend can record a
reviewed keep or remove decision on an individual original unresolved frame.
The saved plan retains the original measurements and algorithm selection.
Its separate, versioned `plan.manual_conflict_resolution` history records
the problem group, zero-based frame index, decision, and any optional review note. A
reset is a new history entry and leaves the frame unresolved again.

The engine reconstructs the original plan, validates every manual decision
against the original conflict set, and checks the effective partition and
duration at the original proposed rational rate. Preparation, execution,
and independent audit still use the same source identity, timeline, stream,
and output checks. Any history change requires a new binding and approval,
even if the effective frame indices are identical. A saved plan from the
desktop can be used via `--analysis-file`. Its manual history is part of the
binding, and an output with manual decisions requires visual review.

## Encoding, timing and audio

| Option | Profile |
| --- | --- |
| `--encoder ffv1` | Default. Lossless FFV1 in Matroska. Copies supported PCM. |
| `--encoder h264` | H.264 in MP4. Copies AAC. `--quality 0` is lossless and is the default. Values 1–51 select lossy CRF and require output review. |
| `--threads auto\|N` | CPU worker budget for preparation, encoding and validation. `auto` uses FFmpeg's available logical CPU count, up to 64. Set `N` to an integer from 1 through 64. |

The CPU budget is a runtime option and can change between preparation,
execution, and validation with the same approval. Scans reserve capacity
for ordered frame measurements and use up to 16 decoder workers. During
encoding, roughly a third of the budget goes to the decoder and most of
the rest goes to the encoder. Frame selection and timestamp assignment
are sequential. FFV1 uses more slices on sufficiently large frames to
make additional encoder workers useful. Each FFmpeg stage uses one worker
with `--threads 1`. FFmpeg also runs demuxing, muxing and pipeline
coordination, so process CPU usage can exceed one logical CPU in that mode.

The CLI displays elapsed phase time on stderr. Frame-processing phases
show processed frames and average FPS. Known totals give percentages and
estimated time remaining. During analysis, the reported frame count or
reported media duration can provide an estimate until decode completes.
Encoding progress comes from FFmpeg through a separate pipe. JSON and
CSV output retain their own stdout and file formats.

The full-clip selection uses presentation-order indices. The encoder
rebuilds the rational timestamp grid at the target's original video
origin. The guarded executor can use a fixed, alternating, or rational
expression with explicit exception ranges for the approved frame recipe.
It evaluates the exact candidate expression with libavutil for every
source frame and checks it against the retained indices. A large
exception set, parse failure, mismatch, or absence of a smaller
expression leaves the balanced decision tree in use. For supported
nonzero origins the encoder uses a shared clock that can
represent both the start and the output frame period. Positive video
origins are supported within the backend's integer limits. Negative video
origins and timestamp grids beyond those limits are rejected. The output
video duration may differ by at most one output frame period from the
original interval. Video start and individual output PTS must agree with
the intended grid within one output tick. Audio packet timing is compared
in absolute presentation time, using the sum of input and output stream
ticks as the rounding bound. Packet payloads, counts, order, trim side
data, channel layout, codec configuration and timing must agree. Together
these checks preserve the original A/V start relationship and constrain
end drift to the approved video boundary and muxer rounding.

The backend invokes the local FFmpeg executable at `/usr/bin/ffmpeg` with
an argument vector. It uses a pinned read-only input and a private staging
directory beside the destination. It audits the staged file and publishes
through an atomic no-clobber hard link. Existing files, aliases, and
symlinks are protected. A filesystem unable to publish by hard link fails
closed. MOV/MP4, Matroska and AVI input are supported for compatible
progressive CFR video. Additional video, subtitles, chapters, attachments,
unsupported side data, changing video layout, HDR and incompatible audio
are rejected. Known container-generated bookkeeping tags can change.
The audit checks other preserved container and stream metadata. No
audio repair or resampling is performed.

`--action validate` audits an existing output against the same approved
binding. It checks every retained frame's decoded active-pixel SHA-256
in a lossless profile, video timing and properties, and copied audio.
It measures residual cadence in the output with the built-in A01/A05
defaults in the same output scan. The lossy audit reports index-aligned
SSIM over a reduced luma grid as a diagnostic alongside independently
verified frame counts and timing. It does not certify lossy mapping.
Known mismatches, including introduced exact repeats, fail the audit.
A technically valid output can still require review for a supported
residual cadence, an uninformative output, lossy encoding, or transfer.
Technical validation cannot establish the historically correct frame rate
or subjective lip synchronization.

Preparation and clean technical completion return 0. A completed audit
requiring review returns 3. Execution can publish a technically audited
candidate with status 3. Input, approval, encoder, or audit failures return
a nonzero error and publish no output. The audit JSON reports its status
and the original, target, binding and output digests separately.

## Plan transfer to an edited derivative

Transfer applies the original frame-index selection to the **edited clip**.
Its video and audio are the material encoded and audited. Review the
effect on animated overlays: intentional edits on removed frame slots
are removed with those slots. Both transfer modes require the same
decoded frame count, progressive CFR rate and relative PTS and duration
by index within stream-tick rounding. Both hash the target and require
its own destination- and encoder-specific approval. No cadence search
runs on the derivative.

Request version 1 structural signatures when preparing the original report:

```sh
cliprepair analyze original.mp4 --signatures yes --output json --output-file original.json
cliprepair repair edited.mp4 --analysis-file original.json \
  --destination edited-repaired.mp4 --encoder h264 --source-policy transfer \
  --binding-file edited.binding.json
```

The default assisted check uses a fixed at-most-320-wide area raster,
a 16 by 8 luma grid and four tiles of contrast-relative ordinal gradients.
At least two image tiles must support an anchor. The matcher compares
the same index and its nearby neighborhood without shifting the recipe.
Multiple temporal regions must supply informative anchors. It reports
unverified index intervals where weak texture, duplicate appearance, a
title, or a full-frame replacement obscures the original content. A
short run of consistent, strong displaced matches blocks execution.
Inconclusive evidence also blocks this assisted binding. For older
reports, `--original PATH` can derive signatures from a byte-verified
original without cadence discovery. With neither saved signatures nor
the verified original, assisted correspondence is inconclusive.

A separate timeline-only preparation uses
`--source-policy transfer --transfer-check timeline --declare-frame-alignment yes`.
Choosing `yes` confirms unchanged presentation-order frame slots, with no
insertions, deletions, reorder or retiming, and acknowledges that matching
timing alone cannot independently verify content correspondence. The
binding labels the result operator-declared. It requires a different
approval digest from the assisted workflow and does not inherit its
approval or change its result. Both transfer modes keep a transfer-specific
review status for actual output, including when titles or stills yield
uninformative visual evidence. A successful audit checks that the approved
selection was applied to the derivative. Review the visual result, especially
through unverified intervals and on animated edits at removed frame slots.

## Reviewing a repair

For exact-source review, run the workflow above with a known duplicate cadence and
compatible audio, review the saved frame selection and binding, then
compare the reported packet copy and actual output through the independent
audit. For a source with a video start offset, check lip sync near the
start and end in addition to the packet and video timestamp checks.
For transfer, review an edited derivative with the same frame slots,
inspect assisted anchors and unverified intervals, and verify that the
output keeps the derivative's edits and audio. Exercise timeline-only
transfer separately with an explicit declaration. Review-needed outputs
require owner review before use.
