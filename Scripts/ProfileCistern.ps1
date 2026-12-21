# 1920x1080 DX12, fixed 60 Hz physics. Captures one dry tank bank,
# one active full-size tank and one active mixed-size bank in the same zone.
param([string]$EngineRoot='X:\UnrealEngine')
$ErrorActionPreference='Stop'
$Root=if ($env:DCS_DEMO_ROOT) { (Resolve-Path -LiteralPath $env:DCS_DEMO_ROOT).Path } else { 'X:\MyUnreal\DreamComputeShader' }
$Project=(Resolve-Path "$Root\DreamGroundDemo.uproject").Path
$Editor=Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$Out=Join-Path $Root 'Saved\Validation\Cistern'
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Schedule=(5..16 | ForEach-Object {'{0}:ProfileGPU' -f ($_ * 24)}) -join ','
$Rows=foreach ($Case in 'Idle20','Open1','Open20') {
    $N=if($Case -eq 'Open1'){1}else{20}
    $Active=$Case -ne 'Idle20'
    $LogFile="$Out\$Case.log"
    $Options=@(
        ('"{0}"' -f $Project),'/DreamComputeShader/Examples/PipelineLab/L_Cistern',
        '-game','-dx12','-sm6','-RenderOffscreen','-unattended','-nosplash','-nosound','-nop4',
        '-NoLiveCoding','-NoAutoSave','-ForceRes','-windowed','-ResX=1920','-ResY=1080',
        '-CisternPerf',"-CisternCount=$N",'-benchmark','-fps=60','-benchmarkseconds=7.5',
        '-csvCaptureFrames=395',"-csvExecCmds=$Schedule",
        '-ExecCmds="r.ProfileGPU.ShowUI 0,r.ProfileGPU.TableFormatting 0,r.ProfileGPU.Root *WorldTick*,r.ScreenPercentage 100"',
        ('-abslog="{0}"' -f $LogFile)
    )
    if(!$Active){$Options+='-CisternIdle'}
    $Process=Start-Process -FilePath $Editor -WorkingDirectory $Root -ArgumentList $Options -WindowStyle Hidden -Wait -PassThru
    if ($Process.ExitCode) {throw "UE failed $LogFile"}
    $Log=Get-Content -Raw -LiteralPath $LogFile
    if($Log -match 'Fatal error:|Ensure condition failed|Failed to compile Material|: Error:'){throw "Review $LogFile"}
    $Timings=[regex]::Match($Log,'CISTERN_COST tanks=(\d+) samples=300 GTmedian=([\d.]+) GTp95=([\d.]+) updates=(\d+) errorL=(\S+) dropped=([\d.]+)')
    if(!$Timings.Success -or $N -ne [int]$Timings.Groups[1].Value -or [Math]::Abs([double]$Timings.Groups[5].Value) -gt .001) {throw "Cost or mass check failed $LogFile"}
    $Samples=[regex]::Matches($Log,'(?s)GPU Profile for Frame (\d+) - Graphics.*?Frame Time +: +([0-9.]+)ms(.*?)(?=GPU Profile for Frame |\z)')
    if($Samples.Count -ne 12) {throw "Missing GPU samples $LogFile"}
    foreach($Sample in $Samples) {
        $DCS=[regex]::Matches($Sample.Groups[3].Value,'([0-9.]+)ms +Dcs\.Pipeline\.Cistern\.tick')
        $Passes=[regex]::Matches($Sample.Groups[3].Value,'ms +Dcs\.(CarryFoam|WaterSurface)').Count
        if($DCS.Count -ne [int]$Active -or $Passes -ne 2*[int]$Active){throw "Unexpected GPU queue $LogFile"}
        $Compute=if($Active){[double]$DCS[0].Groups[1].Value}else{0.0}
        [pscustomobject]@{Case=$Case;Frame=$Sample.Groups[1].Value;FrameGPU_ms=$Sample.Groups[2].Value;
            SurfaceGPU_ms=$Compute;Passes=$Passes;LabGTmedian_ms=$Timings.Groups[2].Value;LabGTp95_ms=$Timings.Groups[3].Value;
            MassError_L=$Timings.Groups[5].Value;Dropped_s=$Timings.Groups[6].Value}
    }
    $ScreenshotName=if($Active){"Bank$($N)Open.png"}else{"Bank$($N)Idle.png"}
    $EarlyPath=Join-Path $EngineRoot "Engine\Saved\Validation\Cistern\$ScreenshotName"
    if((Test-Path -LiteralPath $EarlyPath) -and (Get-Item -LiteralPath $EarlyPath).LastWriteTime -gt $Process.StartTime){
        Copy-Item -LiteralPath $EarlyPath -Destination "$Out\$ScreenshotName"
    }
}
$Rows | Export-Csv -LiteralPath "$Out\Performance.csv" -Encoding utf8
$Rows | Group-Object Case | ForEach-Object {
    $F=@($_.Group | ForEach-Object {[double]$_.FrameGPU_ms} | Sort-Object)
    $D=@($_.Group | ForEach-Object {[double]$_.SurfaceGPU_ms} | Sort-Object)
    [pscustomobject]@{Case=$_.Name;GPUmedian=($F[5]+$F[6])*.5;GPUmax=$F[-1];DCSmedian=($D[5]+$D[6])*.5;
        GTmedian=$_.Group[0].LabGTmedian_ms;GTp95=$_.Group[0].LabGTp95_ms}
} | Format-Table
