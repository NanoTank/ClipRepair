# NanoTank ClipRepair

NanoTank ClipRepair is a standalone C++20 library with a CLI for analyzing temporal video defects. P1 records source frames and measures differences between adjacent frames. These measurements provide the basis for later duplicate-frame and cadence detection.

## Build and test locally

Linux x86_64 requires a C++20 compiler, CMake 3.20 or later, a local build tool, `pkg-config`, and the FFmpeg development packages. CMake checks the minimum versions of `libavformat`, `libavcodec`, `libavutil`, and `libswscale`. The optional P1 smoke test uses the `ffmpeg` executable solely to generate the synthetic test clip.

```sh
cmake -S . -B build/p1 -DCMAKE_BUILD_TYPE=Release
cmake --build build/p1 --parallel
ctest --test-dir build/p1 --output-on-failure
```

The build produces `build/p1/cliprepair`, `build/p1/libcliprepair.a`, and `build/p1/libcliprepair.so`. Other CMake projects can use the `cliprepair_static` and `cliprepair_shared` targets. The public headers `<cliprepair/version.hpp>` and `<cliprepair/analysis.hpp>` provide access to version information, analysis, and report generation.

## CLI

The commands below describe the current P1 implementation. The planned V1 interface uses `analyze`, problem groups, value-driven output modes, persisted analysis results, full-file SHA-256 validation, and an explicitly approved repair plan. See the architecture and roadmap for future requirements; these are not yet implemented.

```sh
build/p1/cliprepair --help
build/p1/cliprepair --about
build/p1/cliprepair --version
build/p1/cliprepair analyse INPUT
build/p1/cliprepair analyse INPUT --report REPORT.json --csv FRAMES.csv --analysis-width 640 --quiet
```

Running the CLI without arguments displays help. `--no-banner` hides the banner. `--no-color` and a nonempty `NO_COLOR` value disable ANSI colors. Redirecting output also disables colors. Invalid arguments produce exit code 2.

Analysis reads a local source file and uses the video stream preferred by FFmpeg. `--analysis-width` limits the width of the luma image while preserving the aspect ratio of the pixel raster. The default width is 640 pixels. Analysis measures smaller frames at their original size. `--quiet` suppresses CLI progress messages and the summary. ClipRepair writes reports to new files. The output filesystem must support hard links so ClipRepair can publish completed reports. Existing files, including the source, are protected from being overwritten.

### Report format

The JSON report with `schema_version` 1 contains the program version, analysis parameters, source information, a summary, and individual frame measurements. The CSV file contains the same frame measurement fields in tabular form. Both formats refer to the same selected video stream and use zero-based frame indices in presentation order. `pts` is the presentation timestamp supplied by the decoder. The report stores `best_effort_timestamp` separately in the same stream time base. Time in seconds uses the best-effort timestamp when available and falls back to the PTS. Time positions are relative to the stream's time origin. Missing values appear as `null` in JSON and as empty fields in CSV. The reports flag disagreements between the PTS and best-effort timestamp, as well as time positions that fail to increase strictly.

The checksum is an unsigned CRC-32 of the active image data. A luma difference of zero can occur even when color channels differ. A change in pixel layout makes the luma comparison with the previous frame unavailable. CFR and VFR indications are based on observed frame intervals. Reports omit the source file path. Keep private recordings and reports derived from them out of the repository.

## Documentation and licensing

- [Architecture](docs/ARCHITECTURE.md)
- [Development roadmap](docs/ROADMAP.md)
- [Development status](docs/STATUS.md)

| License | Components |
| --- | --- |
| [GPL-3.0-or-later](COPYING) | CLI, static and shared core library, FFmpeg integration, and shared source-frame analysis. Future components include the plugin loader, Detection Chain, and repair planning and execution. |
| [LGPL-3.0-or-later](LICENSE) | Future public algorithm plugin API, standalone algorithm plugins, plugin SDK, and shared helpers needed exclusively by standalone algorithms. |

LGPL components remain usable independently of the GPL components. Algorithm plugins communicate through the versioned C ABI. They may neither link against the GPL core library nor incorporate GPL-licensed ClipRepair code. See [COPYRIGHT](COPYRIGHT) for attribution.

GPL-enabled FFmpeg libraries are permitted for GPL components. Review all licensing dependencies before each binary release. [FFmpeg licensing information](https://ffmpeg.org/legal.html)
