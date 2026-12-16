# Development rules for NanoTank ClipRepair

## Project language

- English is the primary and authoritative language throughout the project.
- Write all project documentation in English, including README files, architecture decisions, roadmaps, status reports, API documentation, and developer guides.
- Use American English for source code comments, identifiers, commit messages, and default CLI output. Use `analyze` for new CLI interfaces.
- German translations are optional and belong in separate files, such as `README.de.md`. The English version takes precedence whenever a translation exists.
- Preserve existing official license texts verbatim.
- Communication and work requests between the developer and Codex may be in German.

## Development

- Prioritize reliability over feature scope.
- Work only on the explicitly authorized development phase. Expand the scope only with approval and keep changes within this repository.
- Keep the library and CLI separate. Strictly separate detection from repair.
- Follow the release scope in [docs/ROADMAP.md](docs/ROADMAP.md) and binding architecture in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). P3 and later phases remain unassigned until explicitly authorized.
- Analyze and repair only selected problem groups. Never silently optimize unrelated properties; preserve unaffected streams and A/V synchronization where possible. Do not overwrite the source or existing output files.
- Use value-driven CLI options with documented defaults for all optional parameters. Keep analysis, report persistence, source validation, repair planning, and execution separate.
- Validate the full-file SHA-256 before any repair using saved analysis; reject missing or mismatching hashes without a bypass or implicit re-analysis. Require explicit repair approval.
- Preserve intact frames when in doubt. Derive cadences and frame rates from the data. Use shared adaptive sampling and distinguish uninformative intervals from contrary evidence; validate full coverage before full-clip repair. Validate actual repair output before declaring success.
- Keep private videos and measurements derived from them out of commits.
- Use NanoTank <2279938+NanoTank@users.noreply.github.com> as the sole public developer identity. Preserve original upstream attribution and technically necessary service identities. Keep private information out of code, Git metadata, documentation, logs, and artifacts.
- Use GPL-3.0-or-later for the CLI, static and shared core library, FFmpeg integration, source-frame analysis, plugin loader, Detection Chain, and repair planning and execution. Use LGPL-3.0-or-later for the public algorithm plugin API, standalone algorithm plugins, the plugin SDK, and helpers needed exclusively by standalone algorithms.
- Keep LGPL components independent of GPL components. Algorithm plugins may neither link against the GPL core nor incorporate GPL-licensed ClipRepair code. They communicate through the versioned C ABI. GPL-enabled FFmpeg libraries are permitted for GPL components. Review all licensing dependencies before publishing binaries.
- Run targeted tests locally. Avoid automated GitHub Actions CI, unnecessary builds, repeated tests, and benchmarks.
- Every development phase requires explicit acceptance. Update [docs/STATUS.md](docs/STATUS.md) after each completed phase.
- Commits, pushes, tags, and releases each require explicit authorization. Before every commit and push, verify the effective author and committer identities with `git var GIT_AUTHOR_IDENT` and `git var GIT_COMMITTER_IDENT`. Abort if either identity differs from the specified identity. Before pushing, review the intended contents, metadata, and refs for private information.
- Remove clearly attributable, reproducible, and disposable development artifacts after their last use. Retain explicitly requested acceptance artifacts until acceptance. Record disk usage in bytes before and after cleanup.
