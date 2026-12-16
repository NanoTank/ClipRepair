# Development status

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
