# NanoTank ClipRepair

NanoTank ClipRepair 1.1.0 analyzes and repairs clip-wide duplicate-frame cadences. It provides a C++20 library, a CLI, and a Qt 6 desktop frontend for frame inspection, conflict review, and repair. Both frontends use the same detection, saved-plan repair, transfer, and audit engine.

## Install on Linux x86_64

The release archive was built and tested on Ubuntu 26.04 x86_64. It uses the system C and C++ runtimes, FFmpeg 8 libraries (`libavformat.so.62`, `libavcodec.so.62`, `libavutil.so.60`, `libswscale.so.9`), and OpenSSL 3 (`libcrypto.so.3`). Install the `ffmpeg` package for the runtime libraries and `/usr/bin/ffmpeg`, which the repair command uses for encoding. H.264 repair requires FFmpeg with `libx264`. The desktop executable uses the system Qt 6.10 Widgets runtime and platform plugin. On Ubuntu or Kubuntu 26.04, install `libqt6widgets6` for the Widgets runtime, `libqt6waylandclient6` for the Wayland platform plugin, and `qt6-translations-l10n` for translated standard Qt dialogs. The Widgets dependency `libqt6gui6` includes the X11 and offscreen platform plugins. Build from source on systems with a different library ABI.

Download the Linux archive and `SHA256SUMS` from the [1.1.0 release](https://github.com/NanoTank/ClipRepair/releases/tag/v1.1.0). Run the following in the download directory to install into a new directory without elevated privileges.

```sh
sha256sum --ignore-missing --check SHA256SUMS &&
  mkdir cliprepair-1.1.0 &&
  tar -xzf cliprepair-1.1.0-linux-x86_64.tar.gz -C cliprepair-1.1.0 --strip-components=1
./cliprepair-1.1.0/bin/cliprepair-gui
```

For CLI use, run `./cliprepair-1.1.0/bin/cliprepair --version`. Keep the extracted directory together when moving it so the executables can find the algorithm modules and the desktop translation. The archive includes the static and shared core libraries, public headers, and license texts. The `cliprepair-1.1.0-source.tar.gz` release asset contains the corresponding ClipRepair source and build scripts.

## Build and test locally

Linux x86_64 requires a C++20 compiler, CMake 3.20 or later, a local build tool, `pkg-config`, the FFmpeg development packages, and OpenSSL development files for SHA-256. CMake checks the minimum versions of `libavformat`, `libavcodec`, `libavutil`, and `libswscale`. Install `ffmpeg`, `ffprobe`, and Python 3 to run the full six-group regression suite. Python is only needed for development tests.

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel
ctest --test-dir build/release --output-on-failure
cmake --install build/release --prefix "$PWD/build/install"
```

The build produces `cliprepair`, `libcliprepair.a`, `libcliprepair.so`, and the separately built modules in `plugins/algorithms`. Projects that build ClipRepair as a CMake subdirectory can use the `cliprepair_static` and `cliprepair_shared` targets. Link installed static consumers with the FFmpeg libraries, OpenSSL Crypto, and the platform thread and dynamic-loader libraries. The public headers include `<cliprepair/analysis.hpp>`, `<cliprepair/detection.hpp>`, `<cliprepair/repair.hpp>`, and the LGPL `<cliprepair/plugin.h>` for independent algorithm modules. Build the binary archive from the Release configuration with `cpack --config build/release/CPackConfig.cmake -B build/packages`.

### Build the 1.1.0 desktop frontend

On Kubuntu, install `qt6-base-dev` and `qt6-l10n-tools` in addition to the CLI build dependencies. Install `qt6-translations-l10n` for translated native Qt dialogs. The default `CLIPREPAIR_BUILD_GUI=OFF` builds without Qt.

```sh
cmake -S . -B build/gui -DCMAKE_BUILD_TYPE=Release -DCLIPREPAIR_BUILD_GUI=ON
cmake --build build/gui --parallel
ctest --test-dir build/gui --output-on-failure
cmake --install build/gui --prefix "$PWD/build/cliprepair-1.1.0"
./build/cliprepair-1.1.0/bin/cliprepair-gui
```

The [desktop guide](docs/GUI.md) covers media inspection, plan review, transfer, layout, and local installation.

## CLI

### Duplicate-frame analysis

```sh
cliprepair analyze --help
cliprepair analyze INPUT --output plan
cliprepair analyze INPUT --output json --output-file analysis.json
cliprepair analyze INPUT --algorithm nanotank.a01 --output csv
```

[Duplicate-frame analysis and command export](docs/DUPLICATE_FRAMES.md) documents
the settings, report, supported timing, standalone command safeguards, and
acceptance procedure.

### Saved-plan repair and transfer

Use [Saved-plan repair and independent audit](docs/REPAIR.md) for the
approved execution workflow, AAC and PCM profiles, and assisted or
timeline-only plan transfer. The approved encoder uses the local FFmpeg
executable at `/usr/bin/ffmpeg`.

Unresolved frame conflicts block execution even with approval. Assisted
transfer can leave intervals visually unverified. Timeline-only transfer
depends on the operator's declaration of unchanged frame slots. Review
transferred output before using it.

Analysis and repair accept `--threads auto|N`. The default `auto` uses the
available logical CPUs, up to 64. Progress and phase timings go to stderr.
JSON and CSV remain available on stdout or in report files.

### Source-frame measurements (P1)

The established `analyse` spelling retains its P1 options and report format.

```sh
cliprepair --help
cliprepair --about
cliprepair --version
cliprepair analyse INPUT
cliprepair analyse INPUT --report REPORT.json --csv FRAMES.csv --analysis-width 640 --quiet
```

Running the CLI without arguments displays help. `--no-banner` hides the banner. `--no-color` and a nonempty `NO_COLOR` value disable ANSI colors. Redirecting output also disables colors. Invalid arguments produce exit code 2.

Analysis reads a local source file and uses the video stream preferred by FFmpeg. `--analysis-width` limits the width of the luma image while preserving the aspect ratio of the pixel raster. The default width is 640 pixels. Analysis measures smaller frames at their original size. `--quiet` suppresses CLI progress messages and the summary. ClipRepair writes reports to new files. The output filesystem must support hard links so ClipRepair can publish completed reports. Existing files, including the source, are protected from being overwritten.

#### P1 report format

The JSON report with `schema_version` 1 contains the program version, analysis parameters, source information, a summary, and individual frame measurements. The CSV file contains the same frame measurement fields in tabular form. Both formats refer to the same selected video stream and use zero-based frame indices in presentation order. `pts` is the presentation timestamp supplied by the decoder. The report stores `best_effort_timestamp` separately in the same stream time base. Time in seconds uses the best-effort timestamp when available and falls back to the PTS. Time positions are relative to the stream's time origin. Missing values appear as `null` in JSON and as empty fields in CSV. The reports flag disagreements between the PTS and best-effort timestamp, as well as time positions that fail to increase strictly.

The checksum is an unsigned CRC-32 of the active image data. A luma difference of zero can occur even when color channels differ. A change in pixel layout makes the luma comparison with the previous frame unavailable. CFR and VFR indications are based on observed frame intervals. Reports omit the source file path. Keep private recordings and reports derived from them out of the repository.

## Documentation and licensing

- [Architecture](docs/ARCHITECTURE.md)
- [Desktop GUI](docs/GUI.md)
- [Algorithm plugin ABI](docs/PLUGIN_ABI.md)
- [Development roadmap](docs/ROADMAP.md)
- [Development status](docs/STATUS.md)
- [1.1.0 release notes](docs/RELEASE_NOTES_1.1.0.md)
- [1.0.0 release notes](docs/RELEASE_NOTES_1.0.0.md)

| License | Components |
| --- | --- |
| [GPL-3.0-or-later](COPYING) | CLI, desktop frontend, static and shared core library, FFmpeg integration, shared source-frame analysis, plugin loader, Detection Chain, repair planning, command export, repair execution, and output audit. |
| [LGPL-3.0-or-later](LICENSE) | Public algorithm plugin API, standalone algorithm plugins, plugin SDK, and shared helpers needed exclusively by standalone algorithms. |

LGPL components remain usable independently of the GPL components. Algorithm plugins communicate through the versioned C ABI. They may neither link against the GPL core library nor incorporate GPL-licensed ClipRepair code. See [COPYRIGHT](COPYRIGHT) for attribution.

The release archive ships ClipRepair binaries and uses distribution-provided FFmpeg, OpenSSL Crypto, Qt, and system runtimes. The algorithm modules use the system runtimes and communicate with the core through C ABI version 1. [FFmpeg licensing information](https://ffmpeg.org/legal.html) · [OpenSSL license](https://openssl-library.org/source/license/index.html) · [Qt open-source licensing](https://www.qt.io/development/open-source-lgpl-obligations)
