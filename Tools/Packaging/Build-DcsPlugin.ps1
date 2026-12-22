#requires -Version 7.2
# SPDX-License-Identifier: MIT
[CmdletBinding()]
param(
    [string]$EngineRoot,
    [Parameter(Mandatory)][string]$Output,
    [switch]$StrictIncludes,
    [switch]$NoCompileUAT
)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. "$root/.skill/Environment.ps1"
$engine=Resolve-DcsEngine $EngineRoot ''
if ($root -eq (Join-Path $engine 'Engine/Plugins/Marketplace/DreamComputeShader')) {
    & "$root/Scripts/CheckSharedPlugins.ps1" -EngineRoot $engine
}
& "$root/Tools/Tests/Test-DcsRepository.ps1"
$out=[IO.Path]::GetFullPath($Output)
if ((Test-Path -LiteralPath $out) -or $out.StartsWith($root+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or
    $out.StartsWith($engine+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)) {
    throw 'Use a fresh directory outside both the engine and the plugin. BuildPlugin empties its destination.'
}
# UAT normally copies the entire checkout including LFS, git and build caches.
# Start with just the tracked, materialized files and keep the build separate from the live shared installation.
$export=Join-Path $out 'Input/DreamComputeShader'
$destination=Join-Path $out 'Package'
[void][IO.Directory]::CreateDirectory($export)
$files=git -C $root -c core.quotepath=false ls-files
if ($LASTEXITCODE -or !$files) {throw 'Build from a Git checkout with LFS objects present.'}
foreach ($file in $files) {
    if ($file -match '^\.github/|^\.git(attributes|ignore)$') {continue}
    $src=Join-Path $root $file
    $item=Get-Item -LiteralPath $src
    if ($item.PSIsContainer -or $item.LinkType) {throw "Unexpected file type: $file"}
    if ($item.Extension -in '.uasset','.umap' -and $item.Length -lt 1024 -and
        (Get-Content -LiteralPath $src -TotalCount 1 -Encoding ascii) -match '^version https://git-lfs') {throw "Missing LFS content: $file"}
    $to=Join-Path $export $file
    [void][IO.Directory]::CreateDirectory((Split-Path $to -Parent))
    Copy-Item -LiteralPath $src -Destination $to
}
$argsList=@('BuildPlugin',"-Plugin=$export/DreamComputeShader.uplugin","-Package=$destination",'-TargetPlatforms=Win64','-UTF8Output')
if ($NoCompileUAT) {$argsList=@('-NoCompile','-NoCompileUAT')+$argsList}
# Scope non-unity / no-PCH checks to DCS. UAT's global flag rebuilds thousands of engine dependencies.
$previous=$env:DCS_STRICT_INCLUDES
try {
    if ($StrictIncludes) {$env:DCS_STRICT_INCLUDES='1'}
    & "$engine/Engine/Build/BatchFiles/RunUAT.bat" @argsList
} finally {$env:DCS_STRICT_INCLUDES=$previous}
if ($LASTEXITCODE) {throw "BuildPlugin failed ($LASTEXITCODE)."}
# UE 5.8 BuildPlugin deliberately clears EnabledByDefault in the installed descriptor.
# Retain DCS's explicit opt-in metadata even when the package is moved to a different installation.
$descriptor=Join-Path $destination 'DreamComputeShader.uplugin'
$meta=Get-Content -Raw -LiteralPath $descriptor | ConvertFrom-Json -AsHashtable
if (!$meta.Installed -or $meta.EnabledByDefault -eq $true) {throw 'Unexpected engine packaging metadata.'}
if (!$meta.Contains('EnabledByDefault')) {
    $meta.EnabledByDefault=$false
    $meta|ConvertTo-Json -Depth 24 |Set-Content -LiteralPath $descriptor -Encoding utf8NoBOM
}
& "$root/Tools/Tests/Test-DcsRepository.ps1" -PluginRoot $destination -Distribution
# Validate the materialized distribution against its isolated input. UAT rewrites only
# the descriptor. Missing diagnostic fixtures or a linked manual must fail this build.
foreach ($file in Get-ChildItem -LiteralPath $export -Recurse -File -Force) {
    $rel=[IO.Path]::GetRelativePath($export,$file.FullName)
    if ($rel -eq 'DreamComputeShader.uplugin') {continue}
    $copy=Join-Path $destination $rel
    if (!(Test-Path -LiteralPath $copy -PathType Leaf) -or
        (Get-FileHash -LiteralPath $copy).Hash -ne (Get-FileHash -LiteralPath $file.FullName).Hash) {
        throw "Missing or changed distribution file: $rel"
    }
}
foreach ($name in 'DreamComputeShader','DreamComputeShaderExamples','DreamComputeShaderEditor') {
    if (!(Test-Path -LiteralPath "$destination/Binaries/Win64/UnrealEditor-$name.dll")) {throw "Missing DLL: $name"}
}
Write-Output "RESULT BuildPlugin Win64 OK $destination"
