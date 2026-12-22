# Source roots and migration

```text
MyGame/
  MyGame.uproject
  Config/DefaultDreamSource.ini
  DreamSource/Compute/Water/Tank.dcomp
  DreamSource/Compute/Water/Flux.hlsl
  Intermediate/DreamSource/Compute/
  Saved/DreamMCP/
```

Use Project Settings → Dream Source → Compute to set the project-relative Source Directory. The default section in DefaultDreamSource.ini follows this form.

```ini
[/Script/DreamComputeShader.DreamComputeSourceSettings]
SourceDirectory=(Path="DreamSource/Compute")
bAutoReload=True
bEnableMCP=True
```

Commit your text sources. Reports, discovery tokens, snapshots and compiler caches stay local. Resolve a source=file declaration relative to its importing .dcomp. Keep imports in the same source root when using MCP.

| Identifier | Resolution |
|---|---|
| `DreamSource/Compute/Water/Tank.dcomp` | Relative to the project, including its configured directory |
| `Plugin.DreamComputeShader:Basics/Hello.dcomp` | Enabled plugin's DreamSource/Compute directory |
| `plugin:Crowd.dcomp` | Legacy short form for the DCS plugin |
| `Plugin.DreamSimulation:Verdant/Verdant.dcomp` | Source provided by another enabled plugin |
| Local filesystem path | CLI and native APIs only. Prefer portable spellings for saved assets |

The inspector lists enabled roots. It does not search every plugin by bare filename. Qualifying the provider removes ambiguity. Project-relative paths from 0.2 and the previous DCS Pipelines directory still resolve. Providers storing legacy files under Pipelines retain local resolution. For remote checks migrate to registered roots. The content mount remains `/DreamComputeShader/`.
