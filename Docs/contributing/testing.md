# Running validation

Each operation uses an existing project. Close the selected editor before an automation run. The All preset changes levels and enters PIE. Never point it at a project with work that has not been saved.

```powershell
./.skill/gen-diagnostics.ps1 -Check
./Tools/Tests/Test-DcsRepository.ps1
./Tools/Tests/Invoke-DreamComputeTests.ps1 -Project $project -Preset Quick
./Tools/Tests/Invoke-DreamComputeTests.ps1 -Project $project -Preset RHI
./.skill/ci.ps1 -Project $project -EngineRoot $engine
```

Quick runs the language tests without a renderer. RHI runs GPU correctness checks in a D3D12 editor. All includes the editor, real levels, automation fixtures, camera input and timing tests. Supply -EditorTarget if the host target has a different name. When the project has already been built and checked by a host launcher, -SkipBuild avoids rebuilding it. -KeepReports preserves successful raw reports. Use -CaptureInspector with All to capture the rendered Tools panel under Saved/DreamCompute/Reports. A failure keeps the raw report and log in Saved/DreamCompute/Reports by default.

The runner compares every expected registered name with index.json. A missing suite, a failed test or an unexpected process exit fails the run. The source corpus includes intentionally invalid files. Never install the corpus in a user's source root.

## MCP acceptance

The Node test resolves the client's dependencies from a built dream-mcp checkout and creates an isolated workspace registration in the selected project's Intermediate directory. Shut down the selected editor and existing hosts first.

```powershell
node Tools/Tests/Test-DreamComputeMCP.mjs $server $project $engine headless --docs
node Tools/Tests/Test-DreamComputeMCP.mjs $server $project $engine render --docs
```

Add --joint in a host with DreamGUI and DreamShader enabled explicitly. The test requires both peers on the same port and process. It checks authorization and origin refusal, root confinement, the static plan and diagnostic lookup. The render suite also verifies the tail group, step, reset, inspect, texture and instance images, compare and GPU timestamps. Server-owned hosts are stopped in the finally block.

The test checks the host log for dropped HTTP responses even after the last action succeeds. A successful run removes its temporary workspace logs and newly generated previews. Add `--keep-reports` to inspect them. A failed check leaves the files in place.

A [packaged game test](../guides/packaging.md) complements editor validation. A new engine or RHI requires fresh evidence before being listed as tested.
