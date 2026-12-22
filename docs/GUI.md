# ClipRepair desktop guide

ClipRepair 1.1.0 adds an optional Linux x86_64 desktop frontend. It uses
the existing duplicate-frame algorithms, saved analysis, guarded repair,
and technical audit.

## Install and start locally

For the published Linux x86_64 archive, follow the [installation instructions
in the README](../README.md#install-on-linux-x86_64). To build from source,
turn on `CLIPREPAIR_BUILD_GUI`.

Install a C++20 compiler, CMake 3.20 or newer, `pkg-config`, the FFmpeg
development libraries and executable, and OpenSSL development files. On
Kubuntu, install `build-essential cmake pkg-config ffmpeg libavformat-dev
libavcodec-dev libavutil-dev libswscale-dev libssl-dev qt6-base-dev
qt6-l10n-tools`. ClipRepair requires FFmpeg 6 or newer and Qt 6.4 or newer
for the desktop build. Install `qt6-translations-l10n` for localized Qt
standard dialogs and Python 3 for the complete CLI regression suite.

```sh
cmake -S . -B build/gui -DCMAKE_BUILD_TYPE=Release -DCLIPREPAIR_BUILD_GUI=ON
cmake --build build/gui --parallel
ctest --test-dir build/gui --output-on-failure
cmake --install build/gui --prefix "$PWD/build/cliprepair-1.1.0"
./build/cliprepair-1.1.0/bin/cliprepair-gui
```

Open a video from the toolbar, with `Ctrl+O`, or by passing its local
filename as the sole positional argument. The installation can be moved
as a unit. The executable finds modules under `bin/plugins/algorithms`
and its translation under `bin/translations`, independent of the working
directory. For desktop-menu discovery, install to a prefix on your
desktop's data search path and put its `bin` on `PATH`. The desktop entry
and icon install with the GUI. For a CLI-only build, omit
`CLIPREPAIR_BUILD_GUI` or set it to `OFF`.

The GUI uses system Qt libraries and its platform theme. The GUI and
core are GPL-3.0-or-later. A01, A05, and the standalone C plugin header
are LGPL-3.0-or-later and independent of Qt and the GPL core. The local
installation relies on the distribution's Qt packages and notices.
[Qt open-source licensing](https://www.qt.io/development/open-source-lgpl-obligations)

## Analyze and inspect

1. Open a local video. The Source and Media panel reads inexpensive stream
   metadata from the video stream used by the engine. Expand Media Details
   for color, aspect, HDR indicators, and separate audio streams. Declared
   values and observed timing are shown separately. Unknown values stay
   unknown. CFR verification is separate from zero-origin checking.
2. Select **Duplicate frames** and choose **Analyze**. The report shows
   cadence evidence and competing models when available, frame rates in
   locale-formatted decimal FPS and exact fractions (for example,
   `29.970 FPS (30000/1001)`), planned counts, and review requirements.
   The engine continues to use exact rational rates. A supported cadence
   alone does not establish that the saved plan can be executed. The
   planner preserves unresolved conflicts. Execution requires an explicit
   decision for each one and a compatible final duration.
3. Choose **Save Analysis** to write the full JSON to a new file.
   **Load Analysis** opens complete automatic-chain reports, including
   compatible reports produced by the 1.0.0 CLI. Imported bytes are
   preserved. Load does not reanalyze or approve a source. The GUI saves
   structural signatures by default. Change that default in Preferences
   for new analyses. The CLI keeps its existing signatures default.
4. Open **Frame Inspection**. The first pair of player buttons steps one
   frame, the × pair jumps between proposed removals, and the ! pair jumps
   between unresolved conflicts. Each pair works in both directions. Use
   the slider, comma and period, or enter a zero-based number in **Frame**
   and press Enter. The strip marks kept, removed, conflicted, and unverified
   slots. Click the conflict message or one of its frame links in the repair
   plan to inspect the exact preceding and current source frames. Available
   pair evidence is shown below the comparison.
   Each preview shows the verified presentation index and PTS when
   available. An imported report may need a sequential decode to a
   distant frame before a trusted seek index is available. The window
   stays responsive and memory use is bounded. Preview color conversion
   approximately renders the source for inspection, including untagged
   material. HDR previews have no tone mapping and HDR repair remains
   unsupported.

Use the compact playback controls to inspect a fixed range around the
selected frame. Drag the playhead on the same timeline used for single
frames and playback. Lower ticks mark proposed removals, upper chevrons
mark unresolved conflicts, and the colored bracket marks the active
playback range. Nearby frames are decoded in the background. The image
panes keep their size and show the last decoded pair while a new pair
loads. The captions identify which frames are actually displayed.
Playback starts at the first frame in the inspection range and loops
by default. The initial settings are five frames on either side at 3 FPS.
Choose 0–30 frames on either side and 1–30 FPS. The range is shortened at
the beginning or end of the clip. Pause holds the current pair, and Stop
returns to the frame that defined the range. Disable Loop to play the
range once. Moving the slider or using frame navigation ends playback and
inspects the new selection. Playback uses a temporary memory cache of
scaled frames. The frame preceding the range remains available for the
first comparison. The current frame and plan status remain visible
throughout silent playback.

### Resolve an individual frame conflict

Open the conflict in Frame Inspection and compare the two source frames.
Choose **Keep Frame** or **Remove Frame**. The choice applies immediately
to the current frame of the displayed pair, and an optional note can be
entered before choosing. Use **Next Unresolved Conflict** to continue
directly to the next unresolved frame. **Reset to Unresolved**
cancels its current decision and records the reset in **Decision History**.
The original algorithm plan and measurements are preserved. **Save Analysis**
includes the separate manual history in the plan JSON so loading it restores
the decisions. Keep any notes about private material local.

ClipRepair checks the updated frame selection against the original evidence
and the same duration tolerance without running cadence detection again.
The proposed rational rate remains fixed. A remaining unresolved conflict
or incompatible duration prevents preparation. Any edit clears the prepared
binding and requires a new preparation and approval. Manually resolved
output requires visual review even after it passes the technical audit.

## Prepare, approve, and audit

Select a new destination, the FFV1/Matroska profile for compatible PCM
or H.264/MP4 for AAC, and quality. Lossless is the default for either
profile. H.264 CRF 1–51 is lossy and requires visual review. The engine
copies compatible audio and verifies original A/V placement. It
rejects incompatible files or existing destinations. The compact
FFmpeg argument preview is read-only and informational.

**Modify Plan** offers the saved terminal-padding alternative when
available and collects an optional review note and matching rate or phase
confirmations when necessary. **Prepare Plan** verifies the media and
creates a binding for the concrete settings. Review its digest,
source and target identities, selection, destination, encoding settings,
and audit conditions. **Execute Repair** asks for explicit approval of
that binding. Bound edits clear it. CPU budget can change independently
through Preferences. Auto uses the available logical CPUs up to 64.

A completed run shows the published output, frame count and rate,
lossless frame mapping or lossy limitations, copied audio packet checks,
timing, and residual cadence. **Validate Output** independently rechecks a
published file with its approved binding. A failed validation leaves the
file accessible for inspection. You can save the audit JSON or binding
to new files. Review-required outputs have passed technical checks and
still need visual review. Use playback to assess historical cadence and
subjective A/V sync.

## Apply a saved plan to an edited clip

Choose **Apply Plan to Another Clip** after loading or creating an
analysis and select the derivative. The derivative provides the actual
video and audio. Assisted verification is selected first and uses saved
signatures or a byte-verified original. Preparation shows anchor count,
displaced evidence, and unverified intervals. Select an interval to jump
to it in Frame Inspection. Strong contradictions or inconclusive evidence
block assisted execution.

Timeline-only verification is a separate choice. Explicitly confirm
unchanged presentation-order frame slots, with no insertions, deletions,
reordering, or retiming. Equal count and timing cannot establish visual
correspondence. Both modes bind the derivative separately and require
fresh approval. Removed slots can contain animated edits. Inspect
affected regions and review the published result.

## View, language, and operations

**View → Lock Layout** is on by default. You can resize the window or
panel splitters, switch tabs, or show and hide panels from View. Unlock
to rearrange, tabify, or float panels. **View → Dock Panel** brings a
floating panel back to its last dock area. **Restore Default Layout**
restores all panels and re-enables the lock. Floating windows on missing
monitors are moved onto a visible screen when the platform permits it,
or redocked when Wayland positioning is unavailable. A compositor may
still allow movement using the native window frame. ClipRepair guards
panel closure while locked.

ClipRepair remembers the layout, language, CPU budget, and signatures
preference locally. English is the fallback. German follows the system
locale or can be selected explicitly after restarting. Detailed backend
diagnostics and the technical JSON use the engine's English text and
stable schema.

Use Cancel for analysis, preparation, preview, and independent validation.
Cancellation completes at a worker checkpoint. Initial probing, full-file
hashing, or a plugin batch can delay it. During approved execution,
ClipRepair waits for the encoder and audited publication to complete.
This keeps the FFmpeg child and staged output under the engine's control.
Close attempts during active work prompt you to wait or request cancellation
when available. The log stays in memory unless you explicitly save it.

## Review a repair

Start the local installation and open one clip from outside the checkout.
Analyze it, inspect proposed frame removals, and verify that save/load
preserves the plan. Prepare and approve a compatible repair to a new
destination. Review the audit and verify playback and sync. If testing an
edited derivative, use a frame-aligned clip and review its unverified
intervals. In the same session, check layout lock, unlock, floating or
redocking, and reset on your displays. Keep private clips, reports,
bindings, logs, and outputs outside the repository.
