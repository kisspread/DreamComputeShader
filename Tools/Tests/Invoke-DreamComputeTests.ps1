#requires -Version 7.2
# SPDX-License-Identifier: MIT
[CmdletBinding()]
param(
    [string]$Project, [string]$EngineRoot,
    [ValidateSet('Quick','RHI','All')][string]$Preset='Quick',
    [switch]$SkipBuild, [switch]$KeepReports, [switch]$CaptureInspector, [string]$EditorTarget,
    [string]$ReportDirectory
)
$ErrorActionPreference='Stop'
$plugin=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. "$plugin/.skill/Environment.ps1"
$projectFile=Resolve-DcsProject $Project
$root=Split-Path $projectFile -Parent
$engine=Resolve-DcsEngine $EngineRoot $projectFile
$editor=Join-Path $engine 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
$env:PYTHONUTF8='1'

& "$plugin/.skill/gen-diagnostics.ps1" -Check
& "$plugin/Tools/Tests/Test-DcsRepository.ps1"
if (!$SkipBuild) {
    if ($plugin -eq (Join-Path $engine 'Engine/Plugins/Marketplace/DreamComputeShader')) {
        & "$plugin/Scripts/CheckSharedPlugins.ps1" -EngineRoot $engine -ProjectRoot $root
    }
    if (!$EditorTarget) { $EditorTarget=[IO.Path]::GetFileNameWithoutExtension($projectFile)+'Editor' }
    & "$engine/Engine/Build/BatchFiles/Build.bat" $EditorTarget Win64 Development "-Project=$projectFile" -WaitMutex -NoHotReloadFromIDE -NoUBTMakefiles
    if ($LASTEXITCODE) {throw "Editor build failed ($LASTEXITCODE)."}
}

# Fail if UBT cached an old test translation unit or an automation filter silently dropped a suite.
$declared=@(Get-ChildItem -LiteralPath "$plugin/Source" -Recurse -File -Filter '*.cpp' |
    ForEach-Object {
        $body=Get-Content -Raw -LiteralPath $_.FullName -Encoding utf8
        foreach ($match in [regex]::Matches($body,'IMPLEMENT_\w*AUTOMATION_TEST\(\s*\w+\s*,\s*"(DreamComputeShader\.[^"]+)"')) {
            $match.Groups[1].Value
        }
    } | Sort-Object -Unique)
if ($declared.Count -lt 52) {throw "Only $($declared.Count) registered automation tests. Expected at least 52."}
$expected = @(switch($Preset) {
    Quick {$declared | Where-Object {$_ -like 'DreamComputeShader.Language.*'}}
    RHI {$declared | Where-Object {$_ -like 'DreamComputeShader.DCS.GPU.*'}}
    All {$declared}
})
if (!$expected.Count) {throw 'Empty automation selection.'}
$filter = switch($Preset) {
    Quick {'StartsWith:DreamComputeShader.Language.'}
    RHI   {'StartsWith:DreamComputeShader.DCS.GPU.'}
    All   {'StartsWith:DreamComputeShader.'}
}
if (!$ReportDirectory) {$ReportDirectory=Join-Path $root 'Saved/DreamCompute/Reports'}
$ReportDirectory=[IO.Path]::GetFullPath($ReportDirectory)
$run=Join-Path $ReportDirectory ($Preset+'-'+[guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($run)
$log=Join-Path $run 'editor.log'
$flags=@($projectFile)
# ViewportBrush operates on the real town map in the editor world, while PIE tests override their own maps.
if ($Preset -eq 'All') {$flags+='/DreamComputeShader/Examples/PipelineLab/L_MedievalTown'}
$flags+=@("-ExecCmds=Automation RunTests $filter",'-TestExit=Automation Test Queue Empty',
    "-ReportExportPath=$run","-AbsLog=$log",'-NoDreamMCP','-NoAutoSave','-NoWrite',
    '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:NewWindowWidth=1280,[/Script/UnrealEd.LevelEditorPlaySettings]:NewWindowHeight=720','-NoRestoreOpenAssetTabs',
    '-NoLiveCoding','-NoP4','-unattended','-nopause','-nosplash','-nosound')
if ($CaptureInspector -and $Preset -eq 'All') {$flags+='-DcsCaptureInspector'}
if ($Preset -eq 'Quick') {$flags+='-nullrhi'} else {$flags+=@('-d3d12','-sm6','-RenderOffscreen')}
& $editor @flags | Out-Null
$status=$LASTEXITCODE
$index=Join-Path $run 'index.json'
if (!(Test-Path -LiteralPath $index)) {throw "No automation report. Exit $status. See $log"}
$report=Get-Content -LiteralPath $index -Raw | ConvertFrom-Json
$bad=@($report.tests|Where-Object state -ne 'Success')
$missing=@($expected|Where-Object {$_ -notin $report.tests.fullTestPath})
$summary=[ordered]@{
    preset=$Preset;exit=$status;passed=$report.succeeded;warnings=$report.succeededWithWarnings
    failed=$report.failed;missing=$missing;errors=@($bad|ForEach-Object {$_.fullTestPath});tests=@($report.tests.fullTestPath)
}
$summary | ConvertTo-Json -Depth 6 |Set-Content -LiteralPath (Join-Path $ReportDirectory "$Preset.json") -Encoding utf8NoBOM
if ($status -or $bad.Count -or $missing.Count -or $report.failed -or !$report.tests.Count) {
    throw "Failed: $($bad.fullTestPath -join ', '). Missing: $($missing -join ', '). Process exit $status. See $run"
}
if (!$KeepReports -and !(Get-Item -LiteralPath $run).LinkType) {
    foreach ($file in @($index,$log,(Join-Path $run 'index.html'))) {
        if ((Test-Path -LiteralPath $file -PathType Leaf) -and !(Get-Item -LiteralPath $file).LinkType) {Remove-Item -LiteralPath $file}
    }
    if (!(Get-ChildItem -LiteralPath $run -Force)) {Remove-Item -LiteralPath $run}
}
Write-Output "RESULT DreamComputeShader $Preset OK $($report.tests.Count) tests, 0 failed, 0 missing"
