#requires -Version 7.2
# End-to-end checks against a real host. No generated source files are left in the project.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Project,[string]$EngineRoot,[switch]$Device)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. "$root/.skill/Environment.ps1"
$projectFile=Resolve-DcsProject $Project
$engine=Resolve-DcsEngine $EngineRoot $projectFile
$driver=Join-Path $root '.skill/dcs.ps1'
function Invoke-DcsCase([string[]]$Options,[int]$Code=0) {
    $lines=& pwsh -NoProfile -File $driver @Options -EngineRoot $engine -Project $projectFile -Json
    if ($LASTEXITCODE -ne $Code) {throw "dcs $Options exit $LASTEXITCODE. $lines"}
    return (($lines -join [char]10)|ConvertFrom-Json)
}
$info=Invoke-DcsCase @('info')
if (!$info.editor -or $info.plugin -ne 'DreamComputeShader') {throw 'Offline info failed'}
$hello='plugin:Basics/Hello.dcomp'
$plan=Invoke-DcsCase @('dump',$hello)
if (!$plan.ok -or $plan.data.deviceValidated -or $plan.data.resources[0].capacity -ne 65 -or $plan.text -notmatch 'WriteValues') {
    throw 'Plan mismatch'
}
$bad=Invoke-DcsCase @('check',"$root/Tests/Corpus/Binding.bad.dcomp") 1
$d=$bad.diagnostics[0]
if ($d.code -ne 'DCS3004' -or $d.line -ne 8 -or !$d.hint) {throw "Binding diagnostic mismatch: $d"}
$wrongType=Invoke-DcsCase @('check','plugin:SeedCrowd.hlsl') 2
if ($wrongType.diagnostics[0].code -ne 'DCS9002') {throw 'Expected a .dcomp source extension check'}
$missing=Invoke-DcsCase @('check','plugin:Basics/DoesNotExist.dcomp') 1
if ($missing.diagnostics[0].code -ne 'DCS9001') {throw 'Missing file diagnostic mismatch'}
$all=Invoke-DcsCase @('check','-All')
if (!$all.ok -or $all.data.checked -lt 21) {throw 'Missing built-in pipeline checks'}
if ($Device) {
    $compiled=Invoke-DcsCase @('compile',$hello)
    if (!$compiled.data.deviceValidated) {throw 'HLSL was not compiled'}
    $sample=Invoke-DcsCase @('inspect',$hello,'-Offset','64','-Count','1')
    if ($sample.data.values[0][0] -ne 128) {throw 'Partial group failed'}
    $comparison=Invoke-DcsCase @('compare',$hello)
    if (!$comparison.data.equal) {throw 'Deterministic replay failed'}
}
Write-Output "RESULT CLI OK. $($all.data.checked) static plans. Device checks: $($Device.IsPresent)"
