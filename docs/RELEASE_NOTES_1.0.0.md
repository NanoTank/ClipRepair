# ClipRepair 1.0.0

ClipRepair analyzes repeated video frames and repairs supported clip-wide
cadences using a reviewable frame-selection plan. The project owner accepted
1.0.0 after visual review, full repair runs, plan-transfer tests, and safety
checks.

## Features

- `analyze` combines A01 frame-difference measurements and A05 adaptive
  fixed and rational cadence detection. It reports supporting, contrary, and
  uninformative evidence across the clip and can save the full analysis as JSON.
  The original `analyse` command still produces source-frame measurements.
- Generate guarded FFmpeg commands for a sample or a compatible full clip.
  The separate `repair` workflow verifies the saved analysis against the
  source's full-file SHA-256 and requires explicit approval of the bound
  selection, target, destination, and encoding settings.
- Repair with lossless FFV1/Matroska and compatible PCM audio, or H.264/MP4
  with copied AAC. ClipRepair audits timing, retained frames, and copied audio
  before publication. Lossless profiles verify exact decoded frame mapping.
- Transfer a saved frame selection to a frame-aligned edit through assisted
  structural matching or an explicit timeline-only alignment declaration.
- Install the Linux x86_64 CLI, static and shared GPL-3.0-or-later core
  libraries, and independent LGPL-3.0-or-later algorithm modules and C header.

## Known limitations

- **Unresolved frame conflicts deliberately block execution.** A
  cadence-consistent frame difference can still be real motion or a color
  change. Approval cannot override the conflict. Unsupported global cadence
  also blocks execution. Changing cadence and missing-frame reconstruction
  are outside this release's scope.
- **Plan transfer has limited visual verification.** Assisted matching can
  leave titles, stills, and replaced intervals unverified even when enough
  other anchors support alignment. Inconclusive or contradictory assisted
  evidence blocks that binding. Timeline-only transfer checks decoded frame
  count and timing and relies on the operator's declaration of unchanged
  frame slots. Both workflows require review of the derivative output.
- Repair supports compatible progressive constant-frame-rate video. Standalone
  command export requires a zero video origin. Saved-plan repair supports
  compatible positive origins. HDR, incompatible audio, and unsupported
  ancillary streams or metadata can block repair. Report and output publication
  require hard-link support on the destination filesystem.
- Lossy H.264 requires review. Its audit verifies structural properties and
  reports a similarity diagnostic. The audit cannot establish the historically
  correct frame rate or subjective lip synchronization.

## Release assets

- `cliprepair-1.0.0-linux-x86_64.tar.gz` contains the installable distribution
  built for Ubuntu 26.04 x86_64 with system FFmpeg 8 and OpenSSL 3.
- `cliprepair-1.0.0-source.tar.gz` contains the corresponding ClipRepair source.
- `SHA256SUMS` covers both archives.

See the [installation instructions](https://github.com/NanoTank/ClipRepair/blob/v1.0.0/README.md#install-on-linux-x86_64)
and the [repair and audit guide](https://github.com/NanoTank/ClipRepair/blob/v1.0.0/docs/REPAIR.md).
