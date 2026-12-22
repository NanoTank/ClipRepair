# Development roadmap

Development phases (P0, P1, P2, ...) are implementation and acceptance checkpoints, not release versions. Each phase requires explicit acceptance. Release scope does not authorize implementation of a later phase.

| Phase | Goal | Status |
| --- | --- | --- |
| P0 | Project foundation | Accepted |
| P1 | Source-frame analysis using FFmpeg/libav | Accepted |
| P2 | Plugin architecture and adaptive duplicate-frame/global cadence detection | Accepted |

P3 and all subsequent phase assignments remain open. No release date or minimum number of algorithms is prescribed.

## Version 1.0.0 — Duplicate-frame analysis and repair

Functionally accepted on 2026-12-22. The release scope is listed in the
[1.0.0 release notes](RELEASE_NOTES_1.0.0.md).

- Identify exact and perceptually equivalent repeated frames, including differences caused by compression, and distinguish them from meaningful motion whenever possible.
- Detect a single clip-wide cadence, including period and phase, from the data; do not assume a particular cadence or conversion ratio. Support practical constant-cadence cases resulting from incorrect encoding or frame-rate conversion, including VFR-to-CFR conversions where evidence supports a safe repair.
- Run only algorithms relevant to the selected problem group (`duplicate-frames` in V1). Combine evidence from algorithms evaluating identical sequences; allow parallel and adaptive execution.
- Discover cadence adaptively using shared, randomized, non-overlapping sequences distributed across the timeline. Continue until sufficient evidence or exhaustion; distinguish uninformative static intervals from contradictions. Explore globally predictable rational conversion patterns separately from changing cadence segments; V1 support depends on validation.
- Validate the global hypothesis across the clip before proposing full-clip repair. Report inconsistent, unsupported, static/ambiguous, or otherwise insufficient evidence instead of forcing a cadence. Users may split clips manually. Automatic segmentation and repair of changing cadence are out of scope.
- Derive the corrected frame rate and exact frame-removal decisions; provide safe FFmpeg commands for a representative test range and the full clip. Preserve duration and A/V synchronization; do not interpolate or add frames. Refuse an unsafe plan.
- Validate actual repaired output: retained frames, output rate and timestamps, duration, A/V synchronization, and the absence of the targeted cadence or introduced defects. Do not declare success solely from encoder exit status.
- Separate analysis from repair. Save a versioned, complete analysis result; reuse it without running detection again after verifying the full-file SHA-256 of the supplied source.
- Present a transparent repair plan, allow modification and command export, and require explicit approval to execute. Never overwrite the source or silently repair unrelated defects.
- Preserve resolution, color properties, audio streams, subtitles, chapters, and metadata wherever technically possible when they are not selected for repair; disclose unavoidable changes. Audio repair is not planned.
- Keep processing local and provide a practical CLI. Measure end-to-end throughput and decode-only throughput; aim to approach decoding speed without sacrificing reliability. Validate on synthetic positive and negative cases and real material. Do not equate exact-match measurements with a validated detector.

The accepted release deliberately refuses unresolved frame conflicts. Saved
plans can be transferred to frame-aligned edits, with limited visual
verification in assisted mode and operator-declared alignment in timeline-only
mode. Both require output review. Future implementation phases remain open.

## Version 2.0.0 — Spatial quality and encoding optimization

- Detect likely artificial upscaling and estimate effective detail resolution, distinguishing coded resolution from inferred source resolution. Report uncertainty rather than claiming exact historical resolution.
- Assess existing compression artifacts and recommend a suitable target resolution and encoding settings that preserve visible information.
- Use representative test encodes and perceptual comparisons where appropriate; estimate savings and recommend no change when further encoding is not beneficial.
- Expose independent, opt-in problem groups. Combine compatible selected repairs into one encoding pass where possible, without applying unselected optimizations.

## Future development — unversioned, no fixed priority

- Detection and automatic segmentation of changing cadence; distinct repair strategies per segment.
- Missing-frame detection and possible reconstruction, complex and irregular temporal defects.
- Optional acceleration, additional detectors, and integration with other applications, including a possible GUI.

These items are not committed to P3, Version 2, Version 3, or any other release. Audio defect analysis and repair are not currently planned; keep the architecture open without implementing them. Preserve Shotcut's existing cadence detection.

## P2 and continuing architectural requirements

[Architecture](ARCHITECTURE.md) defines the binding cross-cutting requirements for independently deployable C++20 plugins, versioned C ABI, LGPL/GPL separation, typed shared data provision, problem groups, parallel scheduling, evidence fusion, global cadence validation, extensible findings, value-driven CLI options, and reusable analysis results. The [ABI guide](PLUGIN_ABI.md) documents the implemented P2 contract.

P2 provides safe sample and full-clip FFmpeg commands (20-second middle sample by default, sample audio omitted, lossless FFV1/MKV, compatible full-clip audio copied). See the [CLI guide](DUPLICATE_FRAMES.md) for the actual export constraints.

A future change should support safe publication of report files on filesystems without hard-link support while protecting existing files from being overwritten.
