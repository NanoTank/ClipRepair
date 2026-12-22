# ClipRepair 1.1.0

ClipRepair 1.1.0 adds a Qt 6 desktop frontend for inspecting and repairing
clip-wide duplicate-frame cadences. The project owner functionally accepted
this release on 2026-12-23.

## Features

- Analyze a local clip and review its metadata, cadence evidence, and frame
  selection in the desktop frontend. The frontend shows reported and proposed
  frame rates in decimal FPS and as exact fractions. It supports English and
  German and ships with a locked-by-default dock layout.
- Compare exact presentation-order frame pairs. A shared timeline supports
  single-frame stepping and jumps to proposed removals or unresolved conflicts.
  Slow-motion playback loops over a fixed range around the selected frame with
  a bounded cache and visible plan status.
- Resolve an original frame conflict by keeping the frame, removing it, or
  resetting it to unresolved. Notes are optional. The saved plan records the
  decision history separately from the original algorithm plan. The engine
  revalidates the effective selection without running cadence detection again.
  A changed decision requires a new binding and explicit approval.
- Prepare, approve, and execute a saved plan through the same engine used by
  the CLI. Review technical audit results and independently validate an
  existing output. Assisted and timeline-only transfer are available in both
  workflows. Existing CLI commands and plugin ABI version 1 remain supported.

## Limits

- Unresolved conflicts, unsupported cadence, and selections outside the
  original duration tolerance block execution. A manual decision applies
  only to an original unresolved frame. Manually resolved outputs require
  visual review after the technical audit.
- Repair supports compatible progressive constant-frame-rate video. Use
  FFV1/Matroska with compatible PCM or H.264/MP4 with compatible AAC. HDR,
  unsupported ancillary streams, incompatible audio, and unsupported timing
  can block repair. Report and output publication require hard-link support.
- Assisted transfer can leave intervals visually unverified. Inconclusive or
  contradictory evidence blocks assisted execution. Timeline-only transfer
  requires the operator to confirm unchanged frame slots. Review the
  transferred output, including any affected edits or overlays.
- Playback in Frame Inspection is silent and uses scaled previews. Approved
  repair runs through encoding and audit before publication. Review actual
  playback and lip sync separately from technical validation.

## Release assets

- `cliprepair-1.1.0-linux-x86_64.tar.gz` includes the GUI, CLI, core libraries,
  headers, A01 and A05 modules, German GUI translation, and desktop entry. It
  was built on Ubuntu 26.04 x86_64 and uses system Qt 6.10, FFmpeg 8, and
  OpenSSL 3.
- `cliprepair-1.1.0-source.tar.gz` contains the corresponding source and build
  scripts for the tagged release.
- `SHA256SUMS` covers both archives.

See the [installation instructions](https://github.com/NanoTank/ClipRepair/blob/v1.1.0/README.md#install-on-linux-x86_64)
and the [desktop guide](https://github.com/NanoTank/ClipRepair/blob/v1.1.0/docs/GUI.md).
