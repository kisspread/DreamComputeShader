# DreamComputeShader contributor and agent guide

This UE 5.8 plugin runs stateful GPU programs from `.dcomp` sources. Work in the correct repository. A project may use an engine-level installation, and it may not contain a local Plugins directory at all.

## Authoring a program

1. Read [the quick reference](Docs/cheatsheet.md) and the [language](Docs/language/index.md). Start with a known [basic program](DreamSource/Compute/Basics/) and query unfamiliar symbols.
2. Write project text under `DreamSource/Compute/`, next to any imported HLSL. Keep editable files outside Content. Do not edit the shared plugin to make a single project's pipeline.
3. With Dream MCP call `dream_compute`. Begin with help, reference and lookup. Run check and dump before compile. Run only trusted code on a rendering device.
4. Without MCP, run `pwsh -NoProfile -File .skill/dcs.ps1 check <file> -Project <project.uproject>` from the plugin root. See [CLI options](Docs/tools/cli.md).
5. Inspect or compare a known numerical output. A successful compile cannot establish correct behavior. Check the actual scene for programs requiring host resources. Preserve state on failure. Reset only when explicitly intended.

Workflows are under [.skill](.skill/). Choose create, verify, diagnose or optimize. Do not use Tests/Corpus as user examples. Its invalid files are intentional.

## Plugin maintenance

- Keep public headers, the three existing modules and the /DreamComputeShader/ asset mount compatible. Source structure and boundaries are described in [the manual](Docs/index.md).
- Runtime lives under Source/DreamComputeShader. The language layer is independent of the GPU backend. Keep Compushady calls in the backend or the separate legacy brush.
- Source/DreamComputeShaderEditor owns the inspector, commandlet, Dream MCP endpoint and editor modes. Make changes to actions in one place. Keep Resources/DreamMCP.json, the CLI and both manuals consistent.
- Keep scene-specific cameras, HUDs, provider implementations and gameplay under Source/DreamComputeShaderExamples or in the consuming project. Shared code uses the public water interfaces.
- Add regression evidence. Run the relevant [test preset](Docs/contributing/testing.md) and check the JSON report. A zero process exit alone does not prove that the tests ran. Keep codes stable and regenerate the diagnostic catalog.
- Do not publish, push, replace user assets, change global engine settings or edit engine source without the necessary owner instruction.

## 本机共享安装约定

- DCS 与 Compushady 的开发仓库分别位于本机源码引擎的 `Engine/Plugins/Marketplace/DreamComputeShader` 与 `Engine/Plugins/Marketplace/Compushady`。修改和提交在对应仓库进行，宿主按名称启用。不要在项目 Plugins 目录复制、精简、联接或用子模块重装同名插件。
- DreamWorkshop 和本机 DCS 演示用 `X:/MyUnreal/DreamComputeShader/DreamGroundDemo.uproject` 作为入口，不占用共享工程。构建或安装前运行 `Scripts/CheckSharedPlugins.ps1`，可用 -ProjectRoot 传入本机宿主。构建后加 -CheckBuild 和 -EditorLog 核对实际 DLL。引擎插件变更后用宿主的 `Scripts/EnsureDemoEditor.ps1 -Build` 重建 DreamGroundDemoEditor。保留 UBT 生成的 BuildId。
- 发布工具生成的 BuildPlugin、Cook 和 Stage 副本仅用于验证。不要在生成物中开发。录像优先流式编码。先核对成片、必要证据和复现脚本，再清理本次生成的原始帧、测试构建、缓存和重复日志。记录清理范围和磁盘增量，跳过目录联接，保护源文件、存档、自动保存和回退材料。
