# Development status

## 1.1.0 — Functionally accepted

The project owner functionally accepted ClipRepair 1.1.0 on 2026-12-23.
The accepted desktop frontend provides source metadata, asynchronous
analysis, exact-index frame inspection with cached loop playback, manual
conflict decisions, approval-bound repair, both transfer modes, and
independent output validation. The dock layout is locked by default. English
and German are available. See the [release notes](RELEASE_NOTES_1.1.0.md)
and the [desktop guide](GUI.md).

All seven regression groups passed in the Linux x86_64 Release build.
The six CLI and core groups also passed in the CLI-only build. The
offscreen GUI test group uses synthetic fixtures covering direct manual
conflict decisions with optional notes, reset, persistence, approval invalidation, metadata,
timing, report persistence, stable preview geometry, timeline scrubbing,
fixed-range playback, blocked and approved repairs, transfer,
cancellation, no-clobber publication, and layout recovery. The installed GUI
launched in the local desktop session. The installed plugin discovery and
preview checks also passed from an unrelated working directory.

## 1.0.0 — Functionally accepted

On 2026-12-22, the project owner accepted ClipRepair 1.0.0 after successful
personal visual checks, full repair runs, plan-transfer tests, and safety
tests. The release includes the accepted P0, P1, and P2 work and the V1
repair, audit, and transfer workflows. See the [release notes](RELEASE_NOTES_1.0.0.md)
for the supported profiles and limitations.

All six Release regression groups passed on Linux x86_64 using synthetic
fixtures. They cover the version interface, CLI, source-frame measurements,
cadence and planner decisions, detection and standalone command export,
and saved-plan repair and audit including both transfer modes.

The Linux x86_64 archive was installed in a separate temporary directory.
Installed CLI repair tests passed, including default plugin discovery. Separate
test programs linked against the installed static and shared libraries, and
the installed plugin header compiled as C. The module dependency check found
no links to the GPL ClipRepair core or its FFmpeg and OpenSSL dependencies.

## P0 – Project foundation

P0 was implemented, verified locally, and explicitly accepted.

- A local CMake Release build on Linux x86_64 produced the CLI and the static and shared libraries.
- Both CTest smoke tests, covering the version interface and the CLI, passed. Additional checks on a pseudoterminal verified the banner colors, `NO_COLOR`, and `--no-color`.

## P1 – Source-frame analysis

P1 was implemented and accepted against its technical requirements. A manual check with a real clip confirmed that the numerical measurements reflect the expected cadence.

- The analysis decodes the selected video stream using libavformat 62.3.100, libavcodec 62.11.100, libavutil 60.8.100, and libswscale 9.1.100. The CLI writes a versioned JSON report and an optional CSV report.
- The local Release build produced the CLI and both library variants. Both P0 smoke tests and the P1 smoke test passed. The synthetic FFV1 clip exercises five frames, two exact repeats, defined timestamps, a color-only difference, a numerical luma difference, and protection of the source file.
- The current components use GPL-3.0-or-later. LGPL-3.0-or-later is planned for the future public algorithm plugin API, standalone algorithm plugins, the plugin SDK, and helpers needed exclusively by those algorithms. The architecture and roadmap document the separation through the versioned C ABI.
- Publishing reports on filesystems without hard-link support remains open. All licensing dependencies still need review before a binary release.

## P2 — Requirements update (2026-12-16)

The roadmap and architecture define the revised P2 requirements and V1/V2 scope. This is a documentation-only change; P0 and P1 acceptance remains unchanged. P2 implementation, validation, and acceptance remain pending. Subsequent phase assignments are open. No new algorithm, repair executor, or CLI option is claimed to be implemented by this update.

## Additional P2/V1 requirements (2026-12-16)

Adaptive sequence discovery, globally predictable rational cadence models, and repair-output validation are documented in the architecture and roadmap. Experimental standalone work outside the repository is not an implemented or accepted P2 feature. Exact sampling policies, thresholds, supported rational model families, and performance targets require further validation. No subsequent phase is assigned by this update.

## Experimental repair planner and reference validation (2026-12-16)

Standalone A01/A05 and Repair Planner experiments are recorded in [Repair Planner experiment](REPAIR_PLANNER_EXPERIMENT.md). The reference-aligned video-only test succeeded; the planner reproduced the validated selection as a review-required alternative. This is not a production implementation or P2 acceptance. Source identity, timing, audio, approval and automatic resolution of ambiguity remain open.

## P2 — Accepted

- The project now builds a versioned LGPL algorithm SDK and separately
  deployable A01 and A05 plugins. The GPL host shares the sequential decode,
  exact active-pixel observations, reduced raster, timing, and versioned
  measurements with the Detection Chain.
- Fixed and rational discovery, whole-clip validation, review-required
  corrections and alternatives, conservative frame selection, and full-file
  SHA-256 analysis reports are available through `analyze`. The P1 `analyse`
  command and its reports remain available.
- Standalone FFmpeg export supports a middle sample and full-clip candidates
  for compatible zero-origin progressive CFR sources. Full FFV1/MKV export
  copies compatible PCM and rejects AAC and unchecked streams. The script
  verifies source identity and requires explicit approval before invoking
  FFmpeg. Candidate publication is atomic and refuses an existing path.
- All five local Release CTest groups passed. The numeric checks exercise the
  ported reference cases and compare A05 correlation and margin against the
  Python reference. Independent synthetic clips verify sample and full frame
  selection, actual output timing, two PCM audio streams, and failed exports
  for unsafe inputs. A local analysis-only pass on private positive and
  negative reference material matched the expected detection classifications.
  Review-required and unsupported timing cases still block command export.
- The owner explicitly accepted P2 after visually spot-checking a repaired
  middle sample and observing neither duplicate nor missing frames. The
  technical check matched every decoded sample frame to its planned source
  index and verified the rational frame rate and timestamp grid.
- The accepted standalone export requires a zero video origin and rejects
  incompatible audio in full FFV1/MKV exports. The sample omits audio.
  Conflicting, ambiguous, or insufficient cadence evidence can block export.
  Benchmarking remains deferred. See the [P2 acceptance procedure](DUPLICATE_FRAMES.md#p2-acceptance).

### P2 review follow-up

Replaying the experimental CSV through both planners produced identical
frame decisions. A controlled comparison isolated the export-path discrepancy
to the host's reduced-luma equality guard. The host now checks the
native sample differences before raising a conflict. The bound is one native
code value per non-alpha sample, with exact alpha. Larger or unverified
differences remain review-required as before. A01 metrics and candidate
thresholds retain their existing definitions.

CFR verification now uses decoded timestamps relative to the first frame.
The independent zero-origin export requirement preserves the existing
A/V timing safeguards. Synthetic coverage exercises a small native change,
a hidden chroma change, and a CFR stream with a deliberate nonzero start.
All five local Release CTest groups passed.

### Reference comparison of unresolved native differences

A local reference comparison supported the reviewed selection. That result
applies to the reviewed material only.

A controlled H.264 encode of known exact repeats produced native differences
with unchanged reduced luma. Intentional local chroma edits and localized
motion overlapped the codec residual in amplitude, area, and tile coverage.
These spatial features can explain the observed conflicts during manual
review. They provide insufficient evidence to clear the veto from source
samples alone. P2 retains the veto and its export restriction.

The [architecture](ARCHITECTURE.md#cli-and-repair-planning) now states the
Repair Engine requirement to preserve and verify the original A/V start
offset and the end relationship, including for nonzero video origins.

## V1 — Repair, output audit, and plan transfer

The owner accepted the V1 work packages as part of 1.0.0. The exact-source workflow imports complete
analysis JSON, rebuilds and checks the frame partition from saved evidence,
and binds review and approval to the report, recipe, target bytes,
destination and encoding settings. Conflicting frame decisions still block
execution. The earlier reference investigation supports no general rule to
clear their veto.

The FFV1/MKV and H.264/MP4 profiles stage and audit the result before atomic
publication. The AAC profile verifies copied packet payloads, timing and
priming/padding. A shared frame clock and the output audit preserve the
original A/V start relationship for supported nonzero video origins. The
validator reuses the output decode for exact frame mapping, video timing,
and residual measurements. Lossy output, uninformative or residual cadence,
and derivative output remain review-required as described in the
[V1 workflow](REPAIR.md).

Transfer supports independent target binding, optional versioned structural
signatures, and an explicit timeline-only alignment declaration. Assisted
correspondence can tolerate obscured intervals with sufficient distributed
anchors. Inconclusive or contradictory assisted alignment blocks execution
with that binding. Timeline-only approval acknowledges that equal frame
counts and timestamps cannot prove visual alignment.

All six Release CTest groups passed. The V1 tests exercised two PCM and
two AAC streams, AAC trim evidence, a nonzero video start, exact decoded
frame mapping, independent audit, rejected changes after approval, and
both transfer modes. Synthetic transfer checks covered color changes,
animated titles, a full-frame replacement interval, edited audio, and
incompatible timelines and displaced content. The owner completed a full
real-media repair and confirmed successful visual playback and A/V sync.

### V1 performance follow-up

Analysis and repair now support an automatic CPU budget and manual limits.
Frame progress and phase timings go to stderr. The guarded executor can
replace its selection tree with a smaller cadence expression after
checking it against the approved recipe at every frame index. See the
[decode pass inventory and measurements](REPAIR_PERFORMANCE.md).
All six local Release CTest groups passed after the performance comparisons.
