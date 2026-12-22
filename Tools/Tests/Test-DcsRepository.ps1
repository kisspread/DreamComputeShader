#requires -Version 7.2
# SPDX-License-Identifier: MIT
[CmdletBinding()]
param([string]$PluginRoot=(Split-Path (Split-Path $PSScriptRoot -Parent) -Parent), [switch]$Distribution)
$ErrorActionPreference='Stop'
$root=(Resolve-Path -LiteralPath $PluginRoot).Path
function Read-DcsText([string]$name) {Get-Content -LiteralPath (Join-Path $root $name) -Raw -Encoding utf8}
$uplugin=Read-DcsText 'DreamComputeShader.uplugin' | ConvertFrom-Json
if ($uplugin.EnabledByDefault -ne $false -or $uplugin.Modules.Count -ne 3) {throw 'Check module list or opt-in setting.'}
$manifest=Read-DcsText 'Resources/DreamMCP.json' | ConvertFrom-Json
if ($manifest.plugin -cne 'DreamComputeShader' -or $manifest.id -cne 'compute' -or $manifest.route -cne '/dream/compute' -or
    $manifest.protocol -ne 1 -or $manifest.schema -ne 1 -or $manifest.host.commandlet -cne 'DreamComputeHost') {
    throw 'MCP identity or protocol mismatch.'
}
$unique=@($manifest.actions.name|Sort-Object -Unique)
if ($unique.Count -ne $manifest.actions.Count -or $unique.Count -ne 12) {throw 'Unexpected or duplicate actions'}
foreach ($action in $manifest.actions) {
    if ($action.writes -or $action.name -in @('help','reference')) {throw "Unexpected MCP action: $($action.name)"}
    foreach ($key in $action.args.required) {
        if ($key -notin $action.args.properties.PSObject.Properties.Name) {throw "Missing $key in $($action.name)"}
    }
}
foreach ($r in $manifest.reference) {
    if ((Read-DcsText $r.path).Length -lt 120) {throw "Missing reference: $($r.path)"}
}
foreach ($path in @('LICENSE','ThirdParty/DreamShader/LICENSE','DreamSource/Compute/CloudSurfing/LICENSE.CloudSurfing.txt',
        'Config/DefaultDreamComputeShader.ini','Config/FilterPlugin.ini','Brushes/Ground.hlsl','.skill/dcs.ps1','.skill/Environment.ps1',
        'Tests/Corpus/Binding.bad.dcomp','Tests/Expected/Hello.plan.txt',
        'Shaders/Private/PackTriangles.usf','Shaders/Private/WriteInstanceScene.usf')) {
    if (!(Test-Path -LiteralPath "$root/$path" -PathType Leaf)) {throw "Package is missing $path"}
}
$sourceDir=Join-Path $root 'DreamSource/Compute'
$units=@(Get-ChildItem -LiteralPath $sourceDir -Recurse -File -Filter '*.dcomp')
if ($Distribution -and !$uplugin.Installed) {throw 'Expected the installed plugin descriptor.'}
function Test-DcsFixtureLists {
    $presets=Read-DcsText 'Source/DreamComputeShader/Private/Tests/DreamPresetTests.cpp'
    $body=[regex]::Match($presets,'(?s)Presets\[\]\s*=\s*\{(.*?)\};').Groups[1].Value
    $names=@([regex]::Matches($body,'TEXT\("([^"]+)"\)')|ForEach-Object {$_.Groups[1].Value+'.dcomp'})
    $found=@($units|ForEach-Object {[IO.Path]::GetRelativePath($sourceDir,$_.FullName).Replace('\','/')})
    if (!$names.Count -or (Compare-Object $names $found -CaseSensitive)) {throw "BundledPipelines does not match $($units.Count) sources."}
    if ($names.Count -ne @($names|Sort-Object -Unique).Count) {throw 'Duplicate preset.'}
    $cases=Read-DcsText 'Source/DreamComputeShader/Private/Tests/DreamComputeCorpusTests.cpp'
    $expected=@([regex]::Matches($cases,'\{TEXT\("([^"]+\.dcomp)"\),\s*TEXT\(') | ForEach-Object {$_.Groups[1].Value})
    $actual=@(Get-ChildItem -LiteralPath "$root/Tests/Corpus" -File -Filter '*.dcomp' | ForEach-Object {$_.Name})
    if (!$expected.Count -or (Compare-Object $expected $actual -CaseSensitive)) {throw 'Source corpus does not match registered language tests.'}
}
Test-DcsFixtureLists
foreach ($unit in $units) {
    $body=[IO.File]::ReadAllText($unit.FullName)
    foreach ($m in [regex]::Matches($body,'source\s*=\s*file\s*\(\s*"([^"]+)"\s*\)')) {
        $dependency=Join-Path $unit.DirectoryName $m.Groups[1].Value
        if (!(Test-Path -LiteralPath $dependency -PathType Leaf)) {throw "Missing $dependency"}
    }
}
foreach ($folder in @('Scripts','Tools','.skill')) {
    foreach ($file in Get-ChildItem -LiteralPath "$root/$folder" -Recurse -Filter '*.ps1' -File) {
        $tokens=$errors=$null
        [void][Management.Automation.Language.Parser]::ParseFile($file.FullName,[ref]$tokens,[ref]$errors)
        if ($errors.Count) {throw "$($file.Name) $($errors.Message)"}
    }
}
Write-Output "RESULT repository OK $($units.Count) programs, $($unique.Count) actions, $($manifest.reference.Count) references"
