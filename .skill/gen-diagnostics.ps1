#requires -Version 7.2
# SPDX-License-Identifier: MIT
[CmdletBinding()]
param([switch]$Check)
$ErrorActionPreference='Stop'
$base=Split-Path $PSScriptRoot -Parent
$pattern='^DCS_DIAGNOSTIC\((\w+), (\d{4}), (\w+), "([^"]+)", "([^"]+)"\)$'
$rows=@(foreach($line in Get-Content -LiteralPath "$base/Source/DreamComputeShader/Public/DreamComputeDiagnostics.def" -Encoding utf8) {
    if (!$line.Trim() -or $line.StartsWith('//')) {continue}
    if ($line -cnotmatch $pattern) {throw "Invalid diagnostic declaration: $line"}
    [ordered]@{code="DCS$($Matches[2])";name=$Matches[1];severity='error';stage=$Matches[3];cause=$Matches[4];fix=$Matches[5]}
})
if (!$rows.Count -or @($rows.code|Sort-Object -Unique).Count -ne $rows.Count) {throw 'Missing or duplicate diagnostic IDs'}
$pages=[ordered]@{}
$pages['codes.json']=($rows|ConvertTo-Json -Depth 6)+[char]10
$pages['index.md'] = (@(
    '# Diagnostic reference'
    ''
    'Generated from the compiler catalog. Each diagnostic includes a stable code, a stage, a source span when available and a suggested fix. See [codes.json](codes.json) for tools.'
    ''
    '| Code | Stage | Cause | Fix |'
    '|---|---|---|---|'
    foreach ($row in $rows) {"| $($row.code) | $($row.stage) | $($row.cause) | $($row.fix) |"}
    ''
) -join [char]10)
$dir="$base/Docs/diagnostics"
if (!$Check) {[void][IO.Directory]::CreateDirectory($dir)}
foreach ($pair in $pages.GetEnumerator()) {
    $path=Join-Path $dir $pair.Key
    $expected=$pair.Value.Replace([string][char]13,'')
    if ($Check) {
        if (!(Test-Path -LiteralPath $path) -or [IO.File]::ReadAllText($path).Replace([string][char]13,'') -cne $expected){
            throw "Run .skill/gen-diagnostics.ps1 to update $($pair.Key)"
        }
    } else {[IO.File]::WriteAllText($path,$expected,[Text.UTF8Encoding]::new($false))}
}
Write-Output "DCS diagnostics OK ($($rows.Count) codes)"
