# SPDX-License-Identifier: MIT
function Resolve-DcsProject([string]$Project) {
    if (!$Project) {$Project=$env:DREAM_MCP_PROJECT}
    if ($Project) {
        $item=Get-Item -LiteralPath $Project
        if (!$item.PSIsContainer -and $item.Extension -eq '.uproject') {return $item.FullName}
        if (!$item.PSIsContainer) {throw 'Pass a .uproject or a project directory.'}
        $here=$item
    } else {$here=Get-Item -LiteralPath (Get-Location).Path}
    while ($here) {
        $matchesHere=@(Get-ChildItem -LiteralPath $here.FullName -Filter '*.uproject' -File)
        if ($matchesHere.Count -eq 1) {return $matchesHere[0].FullName}
        if ($matchesHere.Count -gt 1 -or $Project) {break}
        $here=$here.Parent
    }
    throw 'Specify -Project <Game.uproject>, set DREAM_MCP_PROJECT, or run in one project directory.'
}

function Resolve-DcsEngine([string]$EngineRoot,[string]$Project) {
    if (!$EngineRoot) {$EngineRoot=$env:DCS_ENGINE_ROOT}
    if (!$EngineRoot -and $Project) {
        $key=(Get-Content -Raw -LiteralPath $Project|ConvertFrom-Json).EngineAssociation
        if ($key -and $IsWindows) {
            $builds=Get-Item -LiteralPath 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue
            if ($builds) {$EngineRoot=$builds.GetValue($key)}
            if (!$EngineRoot) {
                $launcher=Join-Path $env:ProgramData 'Epic/UnrealEngineLauncher/LauncherInstalled.dat'
                if (Test-Path -LiteralPath $launcher) {
                    $EngineRoot=((Get-Content -Raw -LiteralPath $launcher | ConvertFrom-Json).InstallationList |
                        Where-Object AppName -eq "UE_$key" | Select-Object -First 1).InstallLocation
                }
            }
        }
    }
    if (!$EngineRoot) {
        foreach($start in @($Project,$PSScriptRoot)) {
            if (!$start) {continue}
            $here=Get-Item -LiteralPath (Split-Path -Parent $start)
            while ($here) {
                if (Test-Path -LiteralPath (Join-Path $here.FullName 'Engine/Build/Build.version')) {
                    return $here.FullName
                }
                $here=$here.Parent
            }
        }
        throw 'Cannot resolve the engine. Supply -EngineRoot or DCS_ENGINE_ROOT.'
    }
    $resolved=(Resolve-Path -LiteralPath $EngineRoot).Path
    if (!(Test-Path -LiteralPath (Join-Path $resolved 'Engine/Build/Build.version'))) {throw "Invalid engine: $resolved"}
    return $resolved
}

function Resolve-DcsDemoRoot {
    $root=$env:DCS_DEMO_ROOT
    if (!$root -and (Get-Command git -ErrorAction SilentlyContinue)) {
        $root=git -C "$PSScriptRoot/.." config --local --get dcs.demoRoot 2>$null
    }
    if (!$root) {throw 'Set DCS_DEMO_ROOT to the example project directory.'}
    return (Resolve-Path -LiteralPath $root).Path
}
