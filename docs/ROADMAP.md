# Development roadmap

| Phase | Goal |
| --- | --- |
| P0 | Project foundation |
| P1 | Source-frame analysis using FFmpeg/libav |
| P2 | Adaptive duplicate-frame and cadence detection |
| P3 | Changing cadences, sporadic duplicates, VFR, and uncertainty |
| P4 | Practical acceptance of duplicate-frame detection |
| P5 | Repair planning and parameter-driven FFmpeg output |
| P6 | Release 0.1.0 |

## Requirements from P2 onward

- Implement all detection algorithms as independently buildable and updatable C++20 plugins under `algorithms/`. Each plugin has its own source files and CMake target. The `.so` files go in `plugins/algorithms/` under the build or installation directory by default. Adding a plugin requires no changes to or rebuilds of the core, CLI, Detection Chain, or existing plugins.
- P2 introduces the public, versioned C ABI, a Linux loader with automatic discovery and configurable trusted search paths, and the Detection Chain driven by plugin metadata. The ABI excludes STL objects and exceptions and defines memory ownership. The loader checks compatibility and detects broken plugins and duplicate IDs before execution. Metadata includes an ID, display name, algorithm version, API version, author, description, default priority, and parameters.
- Define the concrete C ABI before implementing P2. A typed data provider with stable keys and versioned data interfaces supports extensible input data and algorithm parameters, declared required and optional data, distinct states for missing, unknown, and invalid data, and block access to measurement arrays and ranges. Track the ClipRepair version, plugin ABI version, algorithm version, and measurement versions independently. Prioritize backward compatibility and preserve the semantics of published interfaces and measurements. Keep internal FFmpeg types out of the public ABI.
- GPL-3.0-or-later applies to host-side components, including the plugin loader, Detection Chain, and future repair components. LGPL-3.0-or-later applies to the public plugin API, standalone algorithm plugins, the future plugin SDK, and helpers needed exclusively by these algorithms. These LGPL components remain usable without GPL code or a link to the GPL core library. The versioned C ABI defines how they communicate with the host. Review all licensing dependencies before publishing binaries.
- The chain uses the same source-frame analysis for all plugins. Execution order, activation, and confidence thresholds are configurable. The chain can run specific algorithms or compare all algorithms. A result includes a status, confidence score, cadence segments, duplicate-frame candidates, uncertainties, contradictions, and coverage. The chain stops when coverage is complete, confidence is sufficient, and there are no relevant contradictions. Otherwise, it considers the next algorithm and leaves uncertain findings unresolved. The chain logs all algorithms it runs and their results. ClipRepair's own algorithms receive unique NanoTank names. Detection derives cadence lengths, phases, and frame rates from the data.
- Reports identify the successful algorithm by ID, name, and version. They also record cadences, phases, cadence changes, duplicate-frame indices, confidence, and source identification. Completed analyses are intended for reuse in repairs without decoding the source again.
- The extensible findings model stores distinct defect types, frame ranges, confidence scores, and optional typed supplementary information. Reports preserve unknown defect types for which no repair is available yet.
- When a cadence can be corrected safely, P2 generates two executable FFmpeg commands, one for a representative sample near the middle of the clip and one for the full clip. The sample has a default duration of 20 seconds and contains no audio. The CLI displays both commands and can optionally save them as shell scripts. The default output is lossless FFV1 in MKV. The full clip retains synchronized audio, unchanged whenever possible. The generator follows the detected frame indices and phases exactly and maps them correctly to local indices for the sample. It excludes additional frame removal, frame generation, interpolation, changes to clip duration without technical justification, and blanket CFR conversion for VFR or incompatible cadences. ClipRepair reports when it cannot generate a safe command. P5 executes repairs automatically.

Additional detectors, interpolation, GPU acceleration, and integration with other applications can be considered after version 0.1.0. Preserve Shotcut's existing cadence detection.

A future change should support safe publication of report files on filesystems without hard-link support while protecting existing files from being overwritten.
