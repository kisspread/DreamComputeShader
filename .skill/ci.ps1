#requires -Version 7.2
# Full gate. Run from a development checkout, with the target editor closed.
[CmdletBinding()]
param([string]$Project,[string]$EngineRoot,[string]$EditorTarget,[switch]$SkipBuild,[switch]$KeepReports)
$ErrorActionPreference='Stop'
& "$PSScriptRoot/../Tools/Tests/Invoke-DreamComputeTests.ps1" @PSBoundParameters -Preset All
Write-Output 'ci: OK'
