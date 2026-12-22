# Changelog

## 1.0.0

### Authoring

- Dream Compute programs use the `.dcomp` extension across the runtime, inspector, CLI, MCP and packaging. The plugin and command names are unchanged.
- Added project and enabled-plugin source discovery under DreamSource/Compute, with a configurable project root and compatibility for old DCS paths.
- Added a Tools menu inspector for static plans, HLSL checks, small GPU probes and project-owned starter files.
- Added a host-independent PowerShell driver and a protocol 1 endpoint for dream-mcp. The compute tool declares 12 actions. The server also supplies help and reference.
- Added stable DCS diagnostics, a generated JSON catalog, English and Chinese guides and four agent workflows.

### Runtime

- Shared immutable compiled programs across instances of the general pipeline actor. Editor file watchers replace per-actor source polling. Runtime games no longer reparse unchanged files on a timer.
- Added explicit texture-layer inspection and RHI timing for bounded render probes.
- Exposed a reservoir component, optional circuit and flow-provider interfaces. The reference implementation remains in the examples module. Consumers can compile against the runtime interface.

### Examples and release

- Added Hello, Ripple and Mark, now included alongside all original pipelines in the preset checks.
- Split the language front end, device backend, runtime, scene adapters, per-scene code, builders, tests and historical material into dedicated directories.
- Added portable source checks, corpus fixtures, a deterministic staging list and a packaged Crowd test for map overrides and source defaults.
- Included the language test fixtures and packaging rules in the plugin distribution. The build verifies the output against the tracked input files. The game source list excludes the fixtures.
- The joint MCP test now fails on dropped UE HTTP responses and removes successful test workspaces and previews by default.
- Added the companion Dream Waterworks integration in the ZerolUe host. See [integration](Docs/integration/index.md) for its dependencies.

See [compatibility](Docs/guides/compatibility.md) before moving a 0.2 project. Original code and original example assets are MIT licensed. See [credits](THIRD_PARTY.md).

## 0.2

Initial .dcomp execution plans, persistent buffers, indirect work, scene output and editor-hosted examples. Historical [test notes](Docs/history/PipelineValidation.md) describe the configurations used at that time.
