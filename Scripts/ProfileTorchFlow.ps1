# Run from a local DreamGroundDemo checkout using the same camera, time step and precision.
param([string]$EngineRoot='X:\UnrealEngine')
$ErrorActionPreference = 'Stop'
$Root = if ($env:DCS_DEMO_ROOT) { (Resolve-Path -LiteralPath $env:DCS_DEMO_ROOT).Path } else { 'X:\MyUnreal\DreamComputeShader' }
$Project = (Resolve-Path "$Root\DreamGroundDemo.uproject").Path
$Editor = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$Out = Join-Path $Root 'Saved\Validation\TorchFlow'
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Schedule = (6..17 | ForEach-Object { '{0}:ProfileGPU' -f ($_ * 10) }) -join ','
$Rows = foreach ($Case in 'Separate','Batched') {
    $LogFile = "$Out\$Case.log"
    $Options = @(
        ('"{0}"' -f $Project), '/DreamComputeShader/Examples/PipelineLab/L_TorchFlow',
        '-game', '-dx12', '-sm6', '-RenderOffscreen', '-unattended', '-nosound', '-nosplash', '-nop4',
        '-NoLiveCoding', '-TorchGrid', '-TorchStill', '-ForceRes', '-windowed', '-ResX=1080', '-ResY=1080',
        '-benchmark', '-fps=60', '-benchmarkseconds=5', '-csvCaptureFrames=175', "-csvExecCmds=$Schedule",
        '-ExecCmds="r.ProfileGPU.ShowUI 0,r.ProfileGPU.TableFormatting 0,r.ProfileGPU.Root *WorldTick*"',
        ('-abslog="{0}"' -f $LogFile)
    )
    $Groups = 1
    if ($Case -eq 'Separate') {
        $Options += '-TorchSeparate'
        $Groups = 20
    }
    $Process = Start-Process -FilePath $Editor -WorkingDirectory $Root -ArgumentList $Options -WindowStyle Hidden -Wait -PassThru
    if ($Process.ExitCode) { throw "Editor failed. See $LogFile" }
    $Log = Get-Content -Raw -LiteralPath $LogFile
    if ($Log -match 'Fatal error:|Ensure condition failed|Failed to compile Material|: Error:' -or
        ([regex]::Matches($Log,'TORCH_DCS_ACTIVE ')).Count -ne $Groups) { throw "Review $LogFile" }
    $Samples = [regex]::Matches($Log,'(?s)GPU Profile for Frame (\d+) - Graphics.*?Frame Time +: +([0-9.]+)ms.*?([0-9.]+)ms +WorldTick(.*?)(?=GPU Profile for Frame |\z)')
    if ($Samples.Count -ne 12) { throw "Missing frames in $LogFile" }
    foreach ($Sample in $Samples) {
        $Passes = [regex]::Matches($Sample.Groups[4].Value,'ms +Dcs\.Torch\w+').Count
        if ($Passes -ne 16*$Groups) { throw "Unexpected pass count $Passes" }
        $Scopes = [regex]::Matches($Sample.Groups[4].Value,'([0-9.]+)ms +Dcs\.Pipeline\.TorchFlow\.tick')
        if ($Scopes.Count -ne $Groups) { throw "Unexpected number of pipeline scopes" }
        $TotalMs = ($Scopes | ForEach-Object { [double]$_.Groups[1].Value } | Measure-Object -Sum).Sum
        [pscustomobject]@{Mode=$Case; PipelineGPU_ms=[Math]::Round($TotalMs,2); Frame=$Sample.Groups[1].Value; FrameGPU_ms=$Sample.Groups[2].Value;
            WorldTickGPU_ms=$Sample.Groups[3].Value; TorchPasses=$Passes}
    }
    # Boot CSV capture can select the engine's Saved directory before project path resolution.
    $Shot = @("$Out\Grid.png","$EngineRoot\Engine\Saved\Validation\TorchFlow\Grid.png") |
        Where-Object { (Test-Path -LiteralPath $_) -and (Get-Item -LiteralPath $_).LastWriteTime -ge $Process.StartTime } |
        Sort-Object { (Get-Item -LiteralPath $_).LastWriteTime } -Descending | Select-Object -First 1
    if (!$Shot) { throw "No current screenshot for $Case" }
    Copy-Item -LiteralPath $Shot -Destination "$Out\$Case.png"
}
$Rows | Export-Csv -LiteralPath "$Out\BatchComparison.csv" -Encoding utf8
$Rows | Format-Table
$Hashes = Get-FileHash -Algorithm SHA256 -LiteralPath "$Out\Separate.png","$Out\Batched.png"
$Hashes | Format-Table
$Hashes | ForEach-Object { "$($_.Hash)  $(Split-Path $_.Path -Leaf)" } | Set-Content "$Out\Comparison.sha256"
if ($Hashes[0].Hash -ne $Hashes[1].Hash) { throw 'Grid output differs. Inspect both captures.' }
