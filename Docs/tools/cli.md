# Command line

PowerShell 7.2+ runs [.skill/dcs.ps1](../../.skill/dcs.ps1). Start at the plugin root and set `$project` to an existing .uproject. The driver also accepts a directory containing a single .uproject. Without -Project it checks DREAM_MCP_PROJECT and then the working directory's ancestors. Pass -EngineRoot to select an engine explicitly. The driver also reads DCS_ENGINE_ROOT, the engine association and installation location.

```powershell
./.skill/dcs.ps1 info
./.skill/dcs.ps1 check -All -Project $project
./.skill/dcs.ps1 lookup DCS3004 -Project $project
./.skill/dcs.ps1 lookup plugin:Crowd.dcomp -Name Live -Project $project -Json
./.skill/dcs.ps1 compile plugin:Basics/Ripple.dcomp -Project $project
./.skill/dcs.ps1 preview plugin:Basics/Ripple.dcomp -Steps 30 -Project $project
./.skill/dcs.ps1 step plugin:Basics/Hello.dcomp -Offset 64 -Count 1 -Project $project
./.skill/dcs.ps1 inspect plugin:Crowd.dcomp -Resource Live -Count 1 -Project $project
./.skill/dcs.ps1 profile plugin:Basics/Ripple.dcomp -Steps 64 -Project $project
./.skill/dcs.ps1 compare plugin:Basics/Hello.dcomp -Project $project
```

The offline info action starts no engine. The static actions use NullRHI. Device actions use D3D12 with commandlet rendering. Each invocation has a new process. Use [MCP](dreammcp.md) to keep a session alive or reset it. The CLI diagnostics action checks the saved source again. -All is restricted to check. It walks project and enabled plugin roots without saving packages.

Use -Batch for layered programs, -Slice for arrays, -Dt for the simulated time step, -Other for an alternate comparison unit, and -KeepLog to keep a successful run's log. JSON mode returns one structured body, including diagnostics and artifact paths. The driver removes its request and report files. It retains a log after an unexpected engine failure. A preview image is saved under the host's Saved/DreamMCP/artifacts.

Exit codes are 0 for a successful operation, 1 for a source error and 2 for a tool, argument or host failure. A successful compare reports equality in data.equal. A mismatch is a valid comparison. Legacy `-run=DreamPipeline -Source=... -Dump=...` still accepts one file.
