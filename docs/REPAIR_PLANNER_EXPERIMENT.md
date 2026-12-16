# Experimental duplicate-frame repair planner — 0.1.0

Date: 2026-12-16. NanoTank ClipRepair Algorithm Lab. GPL-3.0-or-later planner; existing A05 remains separately licensed. This is a standalone Python experiment, not an accepted P2 implementation or production repair engine.

## Architecture and invariants

A01 measures adjacent decoded-frame differences. A05 discovers and validates a global cadence hypothesis. The Repair Planner translates that hypothesis into a complete, reviewable frame-selection draft. The Repair Engine and Repair Validator remain separate. The planner must not modify the source or execute encoding. Preserve frame zero and intact source frames, including genuine repeated frames outside the inferred conversion pattern. A candidate flag is not proof of a duplicate. Global cadence support is not proof of exact historical FPS or individual frame identity.

The prototype accepts a full sequential A01 CSV starting at source frame zero, derives A05 internally, and optionally accepts exact input FPS as a rational number. It produces a JSON draft with keep/remove indices, model, conflicts, local corrections, alternative terminal trim, and SHA-256 of the measurement CSV. The CSV digest is NOT a source-video digest. Actual source identity, full coverage, timing, audio and approval cannot be verified in this experiment; repair_authorized is always false. A future production plan must bind to the full source file SHA-256 and explicitly validate full coverage before execution. Separate planned frame mapping, output rate/timestamps, duration, stream preservation and A/V synchronization. Preserve the existing V1 scope; no new implementation phase is assigned here.

## Experimental selection rules

1. Reject unsupported global cadence; produce no frame selection.
2. Initially follow the model, preserve all strong contradictions (expected duplicate without an A01 candidate flag), and retain off-model candidates unless a local correction is supported.
3. For an isolated conflict, propose swapping with a unique adjacent model-retained candidate if its mean difference is at least eight times smaller (with a 0.003 floor added to both values). Keep the strong transition. If multiple options or nearby conflicts exist, preserve the conflict and request review. Preserve a strong leading transition. These thresholds are heuristic, not calibrated; an adjacent difference does not prove which historical frame is correct.
4. A short trailing candidate run containing at least two model-retained frames (length at most ceil(3 * period / kept)) can be proposed as possible padding. The conservative draft retains these frames; a separate alternative lists additional removals. Never silently trim a genuine static ending. A short run is not proof of padding, and longer padding is not addressed.
5. Exact-ratio ambiguity, corrections, unresolved contradictions, or uninformative windows require review. Even an ordinary experimental draft is not executable or authorized. No source-frame identity, frame count, or output timing is inferred from filenames.

## Real-data regression snapshot

Measured on the uploaded numeric A01 CSVs, not the private source videos. A05 v0.2.0 unchanged. Indices zero-based; counts include frame zero. No reference CSV is read when planning Original3.

| Dataset | A05 model | Draft retained | Draft removed | Status |
| --- | --- | ---: | ---: | --- |
| Original | fixed 6:5, phase 3 | 16162 | 3232 | experimental_draft |
| Original2 | rational-alternating 1001:500, phase 0 | 5398 | 5407 | experimental_draft |
| Original3 | rational 2400:1001, phase 0 | 4912 | 6863 | review_required |
| Original4 | unsupported | — | — | no_plan |
| Repaired excerpt | unsupported | — | — | no_plan |

Original3: preserve frame 1, swap removal of frame 7201 for frame 7200 (difference contrast 69.27), offer terminal alternative removing model-retained frames 11770 and 11773. Alternative retains 4910 and removes 6865. Compared AFTER planning against the previously validated manual FFmpeg selection, the complete keep-index sets are identical (zero mismatches across 11775 decisions). The conservative draft retains two extra frames. Exact historical ratio remains ambiguous in A05, and terminal padding requires external evidence or user review; the reference must not be used by the production planner.

Previously executed user-side reference validation: 4910 index-aligned frame comparisons against Original4 at 25 FPS, 196.4 seconds, mean SSIM 0.997635, minimum 0.992622, median 0.997899, maximum 0.999559. Earlier timestamp-based comparison returned 0.928130 and an output counter of 4911; normalizing both inputs by decoded frame index and using shortest=1 and repeatlast=0 corrected the comparison. The reference scores support correct frame order but do not establish pixel identity. FFV1 was used for the manual test; audio was excluded. The new planner has not encoded any video. In production, validate frame mapping and original/output timestamps separately; index-aligned comparison is not a substitute for timing or audio validation. Verify both input counts independently; shortest comparison alone cannot establish equal lengths.

A01 and A05 remain unchanged. Eight planner self-tests exercise off-model natural repeats, unique and ambiguous local swaps, unresolved contradictions, short and long static tails, leading conflict, and no global model. All passed in the development environment. The original eleven A05 self-tests were previously passed on the user's machine. Further real clips, severe compression, static/near-static material, mixed cadences, close competing ratios, and independent reference tests remain necessary. The current planner relies on the provisional A01 candidate threshold and does not resolve general timing irregularities, missing frames, long padding or multiple adjacent deviations. A production C++20 implementation, source authentication, A/V preservation, real adaptive decoding, validation and explicit approval are pending.

## Usage

Extract the planner files into the existing Algorithm Lab alongside a05.py v0.2.0. Requires Python 3 and NumPy (existing A05 dependency).

```sh
python3 selftest_planner.py
python3 repair_planner.py a01-original3-320.csv --input-fps 60000/1001 --output-file repair-plan-original3.json
```

The output JSON is a draft, not an executable repair plan. Existing output files are not overwritten. The optional FPS parameter is the input clip rate, not the target rate. Omit it if unknown. All processing is local. No video or measurement CSV is included in the distribution.
