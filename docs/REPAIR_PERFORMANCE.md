# V1 repair performance

The guarded workflow uses an automatic CPU worker budget by default.
Analysis and repair report phase timing and progress on stderr. The
[repair guide](REPAIR.md#encoding-timing-and-audio) describes the budget,
progress, and selection checks.

## Decode pass inventory

| Phase | Video decode | Work performed in the pass |
| --- | --- | --- |
| Analysis | Source | Exact comparisons, shared analysis measurements, and optional correspondence signatures. |
| Prepare | Target | Stream compatibility, frame timing, audio packet structure, and correspondence evidence for the approval binding. |
| Execute, before encoding | Target | Rebuilds the binding from the current input and captures retained-frame and copied-audio evidence for the audit. |
| Encode | Target | FFmpeg decodes through the pinned source descriptor, applies the approved selection, and encodes the candidate. |
| Validate | Candidate or existing output | One decode supplies frame mapping, timing, residual cadence measurements, and lossy-profile diagnostics. The same demux collects copied audio evidence. |

Libav can also read a short prefix while probing streams. The target
scans in preparation and execution revisit the same input when the
commands are called separately. Reusing the earlier scan would require
carrying independently trustworthy evidence across the approval boundary.
The FFmpeg decode in execution revisits the frames used to gather source
evidence. The staged candidate is validated against that separate
evidence before publication. Assisted transfer can require one extra
reference decode when saved structural signatures are unavailable.
Independent validation repeats the target evidence scan and the output
scan. Full-file hashing phases are additional reads of encoded bytes.

## Measurement procedure

The comparison used a Release build with FFmpeg 8.0.1 on a Ryzen 9 7950X
with 32 available logical CPUs. Each input was a deterministic
eight-second 1920×1080 sequence. FFmpeg generated a 25 FPS `testsrc2`
sequence, applied temporal noise with
`noise=alls=6:allf=t+u:all_seed=1651`, and inserted repeats through the
`fps` filter. The audio track was a 440 Hz, 48 kHz sine wave. The fixed
30 FPS input used H.264 with the ultrafast preset and CRF 0, plus AAC.
The rational 32 FPS input used level 3 FFV1 with nine slices and PCM S16LE.

Each comparison read the same input bytes in both modes. Decode-only
wall time measured FFmpeg decoding to the null muxer. Each mode ran
analysis, prepared a binding, and executed and audited the approved
repair. Independent FFmpeg frame hashes matched every retained source
index in each output. Both modes in each profile produced the same
selection and passed the frame, timing, and copied-audio checks. Both
profiles retained 200 frames at 25 FPS. All synthetic outputs remained
review-required because residual cadence evidence was uninformative.

## Measured wall time

| Phase | H.264/AAC `1` | H.264/AAC `auto` | FFV1/PCM `1` | FFV1/PCM `auto` |
| --- | ---: | ---: | ---: | ---: |
| Decode only | 3.693 s | 0.441 s | 7.861 s | 0.898 s |
| Analyze | 4.311 s | 0.747 s | 8.459 s | 1.101 s |
| Prepare approval binding | 3.858 s | 0.552 s | 7.992 s | 1.024 s |
| Execute, total | 61.108 s | 5.190 s | 23.051 s | 3.037 s |
| Execution target decode and evidence | 3.957 s | 0.420 s | 8.162 s | 0.868 s |
| Encoding | 45.658 s | 3.490 s | 7.962 s | 1.174 s |
| Candidate decode and evidence | 11.128 s | 0.905 s | 6.534 s | 0.595 s |
| Execution full-file hashes, combined | 0.347 s | 0.350 s | 0.375 s | 0.378 s |
| Analyze, prepare and execute, combined | 69.277 s | 6.489 s | 39.502 s | 5.162 s |

Automatic scheduling reduced execute wall time by a factor of 11.8 for
H.264/AAC and 7.6 for FFV1/PCM. Average execution CPU use, including
FFmpeg, was 106% and 1,586% respectively for H.264/AAC at `1` and
`auto`. For FFV1/PCM it was 124% and 1,159%. The H.264/AAC audit
verified 376 copied packets in each mode. The FFV1/PCM audit verified
375 in each mode.

## Owner review

The owner confirmed successful visual playback and A/V sync after a full
real-media repair. The technical audit confirmed correct frame mapping,
timing, and copied audio. The performance measurements above use only the
documented synthetic media.
