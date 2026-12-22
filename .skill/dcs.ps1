#requires -Version 7.2
# SPDX-License-Identifier: MIT
[CmdletBinding()]
param(
    [Parameter(Position=0, Mandatory)]
    [ValidateSet('info','check','dump','lookup','diagnostics','compile','step','inspect','preview','profile','compare')]
    [string]$Command,
    [Parameter(Position=1)][string]$Source,
    [string]$Project, [string]$EngineRoot,
    [string]$Name, [string]$Resource, [string]$Other,
    [ValidateRange(0,2047)][int]$Slice=0,
    [ValidateRange(1,2048)][int]$Batch=1,
    [ValidateRange(0,256)][int]$Steps=1,
    [ValidateRange(0.000001,1)][double]$Dt=(1.0/60),
    [ValidateRange(0,1000000)][int]$Offset=0,
    [ValidateRange(1,256)][int]$Count=16,
    [switch]$All, [switch]$Json, [switch]$KeepLog
)
$ErrorActionPreference='Stop'
try {
    . "$PSScriptRoot/Environment.ps1"
    $plugin = Split-Path $PSScriptRoot -Parent
    $descriptor=Get-Content -Raw -LiteralPath "$plugin/DreamComputeShader.uplugin" | ConvertFrom-Json
    $Command=$Command.ToLowerInvariant()
    if ($Command -eq 'info') {
        $info=[ordered]@{
            plugin='DreamComputeShader';version=$descriptor.VersionName;parser='.dcomp'
            source='DreamSource/Compute';platform='Win64';backend='Compushady';rhi='D3D12 SM6'
            powershell=$PSVersionTable.PSVersion.ToString()
        }
        if ($Project -or $EngineRoot) {
            $hostProject=Resolve-DcsProject $Project
            $engine=Resolve-DcsEngine $EngineRoot $hostProject
            $info.engine=(Get-Content -Raw -LiteralPath "$engine/Engine/Build/Build.version"|ConvertFrom-Json) |
                ForEach-Object {"$($_.MajorVersion).$($_.MinorVersion).$($_.PatchVersion)"}
            $info.editor=Test-Path -LiteralPath "$engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
            $info.compushady=Test-Path -LiteralPath "$engine/Engine/Plugins/Marketplace/Compushady/Compushady.uplugin"
        }
        if ($Json) {$info|ConvertTo-Json -Compress} else {[pscustomobject]$info|Format-List}
        exit 0
    }
    if ($All -and ($Command -ne 'check' -or $Source)) {throw 'Use -All with check and no filename.'}
    if ($Command -eq 'lookup' -and !$Name -and $Source -and $Source -notlike '*.dcomp') {$Name=$Source;$Source=''}
    if (!$All -and !$Source -and $Command -ne 'lookup') {throw 'Supply a source file or a plugin: identifier.'}
    $hostProject = Resolve-DcsProject $Project
    $projectDir = Split-Path -Parent $hostProject
    $engine = Resolve-DcsEngine $EngineRoot $hostProject
    $editor = Join-Path $engine 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
    if (!(Test-Path -LiteralPath $editor -PathType Leaf)) {throw "Missing editor: $editor"}
    $params=[ordered]@{batch=$Batch}
    if ($Source) {
        if ($Source -notmatch '^Plugin(\.[\w-]+)?:' -and (Test-Path -LiteralPath $Source -PathType Leaf)) {
            $Source=(Resolve-Path -LiteralPath $Source).Path
        }
        $params.file=$Source
    }
    if ($Name) {$params.name=$Name}
    if ($Resource) {$params.resource=$Resource}
    if ($Other) {$params.other=$Other}
    if ($Command -in @('step','inspect','preview','profile','compare')) {
        $params.slice=$Slice
        $params.steps=$Steps
        $params.dt=$Dt
        $params.offset=$Offset
        $params.count=$Count
    }
    $action=if ($All) {'check-all'} else {$Command}
    $work=Join-Path $projectDir 'Intermediate/DreamSource/Compute/CLI'
    [void][IO.Directory]::CreateDirectory($work)
    $id=[guid]::NewGuid().ToString('N')
    $request=Join-Path $work "$id.request.json"
    $report=Join-Path $work "$id.result.json"
    $log=Join-Path $work "$id.log"
    @{action=$action;args=$params}|ConvertTo-Json -Depth 5|Set-Content -LiteralPath $request -Encoding utf8NoBOM
    $flags=@($hostProject,'-run=DreamPipeline',"-Request=$request","-Report=$report","-AbsLog=$log",
        '-NoDreamMCP','-SCCProvider=None','-NoWrite','-unattended','-nosplash','-nopause','-nosound','-NoP4','-NoRestoreOpenAssetTabs')
    if ($Command -in @('check','dump','lookup','diagnostics')) {$flags+='-nullrhi'}
    else {$flags+=@('-AllowCommandletRendering','-RenderOffscreen','-d3d12','-sm6')}
    $cleanLog=$false
    try {
        & $editor @flags | Out-Null
        $status=$LASTEXITCODE
        if (!(Test-Path -LiteralPath $report)) {throw "No response (editor exit $status). Check build and plugin enablement. See $log"}
        $raw=Get-Content -Raw -LiteralPath $report
        $result=$raw|ConvertFrom-Json
        if ($result.ok -and $status) {throw "Engine exit $status after action. See $log"}
        if ($Json) {Write-Output $raw}
        else {
            foreach ($d in $result.diagnostics) {
                Write-Output ("{0}({1},{2}): {3} {4}: {5}" -f $d.file,$d.line,$d.column,$d.severity,$d.code,$d.message)
                if ($d.hint){Write-Output "  $($d.hint)"}
            }
            if ($result.text){Write-Output $result.text}
            elseif ($result.ok -and $Command -in @('step','inspect','preview','profile','compare')) {
                Write-Output ($result.data|ConvertTo-Json -Depth 8)
            }
            foreach ($a in $result.artifacts){Write-Output $a.path}
            Write-Output "dcs: $($result.summary)"
        }
        $cleanLog = !$KeepLog
        if ($result.ok){exit 0}
        if ($result.outcome -eq 'source-error'){exit 1}
        exit 2
    } finally {
        foreach($file in @($request,$report)) {
            if (Test-Path -LiteralPath $file -PathType Leaf) {Remove-Item -LiteralPath $file}
        }
        if ($cleanLog -and (Test-Path -LiteralPath $log -PathType Leaf)) {Remove-Item -LiteralPath $log}
        elseif ($KeepLog) {[Console]::Error.WriteLine("dcs log: $log")}
    }
} catch {
    [Console]::Error.WriteLine("dcs: $($_.Exception.Message)")
    exit 2
}
