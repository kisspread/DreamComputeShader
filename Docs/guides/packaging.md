# Distributing a plugin and shipping a game

The backend compiles HLSL at runtime. Supply the matching Compushady version and DXC dependencies for the target. The source files are readable NonUFS files. Do not accept arbitrary downloaded shaders as user input. The plugin does not include a precompiled, source-free shipping backend.

## Plugin distribution

Use a complete development checkout with LFS objects present. Set `$engine` to the engine root, `$out` to a **new** directory outside the engine and plugin. UAT creates a temporary build host as part of BuildPlugin.

```powershell
./Tools/Packaging/Build-DcsPlugin.ps1 -EngineRoot $engine -Output $out
```

[Build-DcsPlugin](../../Tools/Packaging/Build-DcsPlugin.ps1) copies the working contents of tracked files to an isolated input tree, avoiding .git and caches. Commit or stage new files first. Use -StrictIncludes to disable unity builds and precompiled headers within all three DCS modules. [FilterPlugin.ini](../../Config/FilterPlugin.ini) keeps the source units, legacy brush, redirects, reference pages, scripts and license notices. The wrapper restores the explicit opt-in field stripped by BuildPlugin and leaves all module manifests to UBT. The script checks the three editor DLLs and the distribution tree. Rebuild for your own engine revision. Never overwrite a local checkout with a generated package.

The plugin package includes the diagnostic fixtures in `Tests/Corpus` and the expected plan in `Tests/Expected`. These are used by the CLI and editor tests. They are outside the source roots and stay out of game staging. Packaging compares each input file except the UAT-generated descriptor with the build output. You can also run `python -B Tools/Tests/check_public_files.py` from the packaged plugin root to check links and examples.

## Game staging

Without a list the module stages .dcomp, .hlsl and .hlsli files from its installed source folder and the project's configured compute folder. Other plugins providing compute sources must declare their own runtime dependencies in their Build.cs. The tiny legacy Ground brush is staged separately. The Unreal cooker still decides which .uasset files to include. Dynamic LoadObject calls for example materials require explicit cooking rules in your project.

For a minimal Crowd build, generate a list in your project. Preview the list before writing it. The tool refuses to replace an existing list except with -Force.

```powershell
./Tools/Packaging/New-DcsStageList.ps1 -Project $project -Source plugin:Crowd.dcomp
./Tools/Packaging/New-DcsStageList.ps1 -Project $project -Source plugin:Crowd.dcomp -OutFile Config/DreamComputeStage.txt
```

This produces two entries. The first selects `plugin:Crowd.dcomp` and the second selects `plugin:SeedCrowd.hlsl`. A project source is expressed relative to the project root. The scanner follows literal file references and quoted #include directives. Add dynamically selected units explicitly. Rebuild the game target when the file list or roots change. Omitting the list restores automatic inclusion.

Run the game acceptance test in an isolated, existing C++ host with a matching editor build. Supply a different fresh output directory. The script cooks L_Crowd, stages a Development game and starts its executable. It checks the final counter and actual GPU integration with both the map's overrides and the language defaults. This test is restricted to non-Shipping builds via -DcsPackageSmoke.

```powershell
./Tools/Packaging/Test-DcsGame.ps1 -Project $project -EngineRoot $engine -Output $gameOut
```

Keep the tool log and verification result. Build products, local cooks and staging directories are regenerable. Keep user saves, recovery data and any previous release archives separate.
