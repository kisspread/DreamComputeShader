#requires -Version 7.2
# SPDX-License-Identifier: MIT
# Print a deterministic staging list to stdout. No files are changed unless -OutFile is supplied.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Project,
    [Parameter(Mandatory)][string[]]$Source,
    [string]$OutFile, [switch]$Force
)
$ErrorActionPreference='Stop'
$plugin = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. "$plugin/.skill/Environment.ps1"
$projectRoot=Split-Path -Parent (Resolve-DcsProject $Project)
$builtins=Join-Path $plugin 'DreamSource/Compute'
$files=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)

function Register-DcsFile([string]$path,[string]$root,[string]$prefix) {
    $full=[IO.Path]::GetFullPath($path)
    if (!$full.StartsWith($root+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)) {
        throw "Source escapes its root: $path"
    }
    $item=Get-Item -LiteralPath $full
    if ($item.PSIsContainer -or $item.Extension -notin '.dcomp','.hlsl','.hlsli') {throw "Not a DCS source: $path"}
    for($cursor=$item; $cursor -and $cursor.FullName -ne $root; ){
        if ($cursor.Attributes -band [IO.FileAttributes]::ReparsePoint) {throw "Refusing a linked source: $path"}
        if ($cursor.PSIsContainer) {$cursor=$cursor.Parent} else {$cursor=$cursor.Directory}
    }
    $id=$prefix+[IO.Path]::GetRelativePath($root,$full).Replace('\','/')
    if (!$files.Add($id)) {return}
    $content=Get-Content -Raw -LiteralPath $full -Encoding utf8
    # Conservative. An explicit source list may include dynamically selected files as well.
    $pattern=if ($item.Extension -eq '.dcomp') {'(?i)\bfile\s*\(\s*"([^"]+)"\s*\)'} else {'(?m)^\s*#\s*include\s*"([^"]+)"'}
    foreach ($m in [regex]::Matches($content,$pattern)) {
        Register-DcsFile (Join-Path $item.DirectoryName $m.Groups[1].Value) $root $prefix
    }
}

foreach ($unit in $Source) {
    if ($unit -match '^(?:plugin|Plugin\.DreamComputeShader):(.+)$') {
        Register-DcsFile (Join-Path $builtins $Matches[1]) $builtins 'plugin:'
    } else {
        Register-DcsFile ([IO.Path]::GetFullPath($unit,$projectRoot)) $projectRoot ''
    }
}
$ordered=@($files|Sort-Object)
if (!$OutFile){$ordered;return}
$target=[IO.Path]::GetFullPath($OutFile,$projectRoot)
if ((Test-Path -LiteralPath $target) -and !$Force) {throw 'Staging file exists. Review it before passing -Force.'}
if (![IO.Path]::GetExtension($target).Equals('.txt',[StringComparison]::OrdinalIgnoreCase)) {throw 'Choose a .txt output.'}
[IO.File]::WriteAllLines($target,[string[]]$ordered,[Text.UTF8Encoding]::new($false))
Write-Output "Wrote $($ordered.Count) files to $target"
