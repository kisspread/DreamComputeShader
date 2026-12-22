# Installation

Use the Unreal Engine 5.8.4 source editor on Win64 with D3D12 and SM6, a C++ build toolchain compatible with that engine and Git LFS for the example assets. The CLI uses PowerShell 7.2+. The optional MCP service uses Node 20 or newer.

## Share one installation

```text
<EngineRoot>/Engine/Plugins/Marketplace/
    Compushady/Compushady.uplugin
    DreamComputeShader/DreamComputeShader.uplugin
```

DCS is opt-in. Put the [tested Compushady source](https://github.com/rdeioris/CompushadyUnreal/tree/c3ef8337c8bbaa9da538d37b405966dee71c98de) in the other directory and keep its platform dependencies and notices. Reuse installed repositories. A project plugin with the same name can shadow the engine installation. Check the paths before changing any existing installation.

Enable the plugin in your existing project's Plugins array, keeping other entries.

```json
{ "Name": "DreamComputeShader", "Enabled": true }
```

The descriptor also enables Compushady and Unreal's ProceduralMeshComponent. Build the entire editor target in Development. Substitute your engine root, project path and editor target.

```powershell
& "$engine/Engine/Build/BatchFiles/Build.bat" MyGameEditor Win64 Development "-Project=$project" -WaitMutex -NoHotReloadFromIDE
```

Use the project's existing launcher if it also checks module manifests. UBT must generate matching BuildIds. Close the affected editor, build the plugin and host together, and reopen the project. For an installation in which both plugins are opt-in, [CheckSharedPlugins.ps1](../../Scripts/CheckSharedPlugins.ps1) can audit duplicate plugin roots and loaded DLL paths. This extra audit checks the local opt-in policy and is independent of the runtime compiler.

## First run

From the plugin root run `./.skill/dcs.ps1 check plugin:Basics/Hello.dcomp -Project $project`. Use [the inspector](../tools/inspector.md) to run a GPU preview. The plugin needs neither Demo assets under /Game nor a service connection. The maps already contain the generated art. To author new pipelines, start with [the source layout](project-layout.md).

The separate [DreamComputeShaderDemo](https://github.com/kisspread/DreamComputeShaderDemo) uses more shared plugins. Its SharedPlugins.json records the revisions used by that host. It does not install dependencies.
