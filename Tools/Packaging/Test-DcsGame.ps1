#requires -Version 7.2
# SPDX-License-Identifier: MIT
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Project, [string]$EngineRoot,
    [Parameter(Mandatory)][string]$Output, [switch]$NoCompileUAT,
    [switch]$SkipBuild, [switch]$SkipCook
)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. "$root/.skill/Environment.ps1"
$uproject=Resolve-DcsProject $Project
$projectDir=Split-Path $uproject -Parent
$engine=Resolve-DcsEngine $EngineRoot $uproject
$projectName=[IO.Path]::GetFileNameWithoutExtension($uproject)
$map='/DreamComputeShader/Examples/PipelineLab/L_Crowd'
$out=[IO.Path]::GetFullPath($Output)
if (Test-Path -LiteralPath $out) {throw 'Specify a new staging directory.'}
if ($root -eq (Join-Path $engine 'Engine/Plugins/Marketplace/DreamComputeShader')) {
    & "$root/Scripts/CheckSharedPlugins.ps1" -EngineRoot $engine -ProjectRoot $projectDir -CheckBuild
}
[void][IO.Directory]::CreateDirectory($out)
$opts=@('BuildCookRun',"-project=$uproject",'-noP4','-unattended','-platform=Win64','-clientconfig=Development',
    '-skipbuildeditor','-nocompileeditor','-stage',"-stagingdirectory=$out/Stage",'-pak',"-map=$map",'-utf8output',
    '-AdditionalCookerOptions=-SCCProvider=None -NoDreamMCP -NoAutoSave')
if (!$SkipBuild) {$opts+='-build'}
if (!$SkipCook) {$opts+='-cook'} else {$opts+='-skipcook'}
if ($NoCompileUAT) {$opts=@('-NoCompile','-NoCompileUAT')+$opts}
& "$engine/Engine/Build/BatchFiles/RunUAT.bat" @opts
if ($LASTEXITCODE) {throw "BuildCookRun failed ($LASTEXITCODE)"}
$binary=Join-Path $out "Stage/Windows/$projectName/Binaries/Win64/$projectName.exe"
if (!(Test-Path -LiteralPath $binary -PathType Leaf)) {throw "Staged game not found: $binary"}
foreach ($source in @('Crowd.dcomp','SeedCrowd.hlsl')) {
    if (!(Get-ChildItem "$out/Stage" -Recurse -Filter $source -File)) {throw "Missing staged file $source"}
}
$log="$out/Smoke.log"
$flags=@($map,'-DcsPackageSmoke','-d3d12','-sm6','-RenderOffscreen','-unattended','-nosound','-nosplash',
    '-NoWrite','-benchmark','-fps=30','-benchmarkseconds=15',("-AbsLog=""$log"""))
$run=Start-Process -FilePath $binary -ArgumentList $flags -WorkingDirectory (Split-Path $binary -Parent) -WindowStyle Hidden -PassThru
if (!$run.WaitForExit(180000)) {throw "Timed out waiting for packaged game pid $($run.Id). See $log"}
if ($run.ExitCode -or !(Test-Path -LiteralPath $log) -or !(Select-String -Quiet -LiteralPath $log -Pattern 'DCS_PACKAGE_PASS')) {
    throw "Stage verification failed ($($run.ExitCode)). See $log"
}
(Select-String -LiteralPath $log -Pattern 'DCS_PACKAGE_PASS').Line
Write-Output 'RESULT packaged game Win64 Development OK'
