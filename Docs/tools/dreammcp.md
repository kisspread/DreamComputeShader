# Dream MCP integration

Use a locally built [dream-mcp](https://github.com/TypeDreamMoon/dream-mcp) with the project root or its .uproject. Enable DreamComputeShader explicitly in that descriptor. The server discovers Resources/DreamMCP.json under the project or Engine/Plugins/Marketplace. Configure the workspace engine root if the engine association is unavailable.

Call dream_compute with an action and an args object. The server adds help and reference. Project source names are project-relative. A plugin source uses Plugin.Name:folder/file.dcs or plugin:folder/file.dcs for DCS. Requests cannot read outside registered roots. The endpoint binds to loopback, rejects browser origins and requires its token. Keep Saved/DreamMCP private. Use -NoDreamMCP to disable it.

| Action | Behavior |
|---|---|
| info | Report engine, RHI, source identifiers and rendering availability |
| lookup | List declarations, explain a DCS code or inspect one file and its ports |
| check | Static validation and import resolution |
| diagnostics | Check the current unit and return the last device error only for the matching revision in this process |
| dump | Inspect the plan, resource shapes, pass order and bindings |
| compile | Validate HLSL on the active RHI without running it |
| inspect | Read a bounded slice of a named persistent resource |
| step | Advance a private instance, report its step count and selected values |
| reset | Replace the named private instance |
| preview | Save a texture or point plot to Saved/DreamMCP/artifacts and return the image |
| compare | Compare a resource byte for byte in two fresh runs or against another source |
| profile | Measure CPU submission, elapsed time and an RHI timestamp interval when supported |

The last seven actions need a rendering process. A headless host can serve the others. Each render probe initializes the program and runs changed once. Tick count defaults to one on a fresh probe. With a named session, inspect and preview default to zero further steps. Use reset after a source change. Session state is private to the process. Up to four sessions are retained. Compare always runs fresh.

Only run trusted sources. A probe accepts self-contained programs with no host input, external texture, dirty range or rectangle. Limits include 64 MiB of declared resources per instance, 256 steps and 4096 potential passes. These limits do not constrain the kernel body. Inspection uses an explicit GPU fence, excluded from the timing interval. Returned resourceBytes counts declared storage, not actual GPU allocation. A point plot shows XY positions rather than a scene render. Integer channels in texture previews clamp to the display range.

```json
{"action":"preview","args":{"file":"plugin:Basics/Ripple.dcs","steps":30}}
```
