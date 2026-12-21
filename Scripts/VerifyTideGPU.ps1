# Fixed delta test with asynchronous 64-byte telemetry. No per-frame GPU readback.
param([string]$EngineRoot='X:\UnrealEngine', [switch]$AnalyzeOnly)
$ErrorActionPreference='Stop'
$Root=if ($env:DCS_DEMO_ROOT) { (Resolve-Path -LiteralPath $env:DCS_DEMO_ROOT).Path } else { 'X:\MyUnreal\DreamComputeShader' }
$Project=(Resolve-Path "$Root\DreamGroundDemo.uproject").Path
$Editor=Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$Out=Join-Path $Root 'Saved\Validation\Tide'
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Expected=@{}
$Rows=foreach($Variant in 'Sparse','Dense','NoSecondary') {
    $LogFile="$Out\$Variant.log"
    if(!$AnalyzeOnly) {
        $Options=@(
            ('"{0}"' -f $Project),'/DreamComputeShader/Examples/PipelineLab/L_Tide',
            '-game','-dx12','-sm6','-RenderOffscreen','-unattended','-nosplash','-nosound','-nop4',
            '-NoLiveCoding','-NoAutoSave','-Multiprocess','-nocef','-NoScreenMessages',
            '-ForceRes','-windowed','-ResX=768','-ResY=432','-TideTour','-TideClean','-TideAudit',
            '-benchmark','-fps=72','-benchmarkseconds=26.5','-ExecCmds="r.AntiAliasingMethod 1,r.ScreenPercentage 100"',
            ('-abslog="{0}"' -f $LogFile)
        )
        if($Variant -ne 'Sparse'){$Options+="-Tide$Variant"}
        $Process=Start-Process -FilePath $Editor -WorkingDirectory $Root -ArgumentList $Options -WindowStyle Hidden -Wait -PassThru
        if ($Process.ExitCode) {throw "UE failed. See $LogFile"}
    }
    $Log=Get-Content -Raw -LiteralPath $LogFile
    if($Log -match 'Fatal error:|Ensure condition failed|Failed to compile Material|: Error:') {throw "Review $LogFile"}
    $Found=@{}
    foreach($Match in [regex]::Matches($Log,'TIDE_STATS ([^\r\n]+)')) {
        $Row=[ordered]@{variant=$Variant}
        foreach($Field in [regex]::Matches($Match.Groups[1].Value,'(\w+)=(\d+)')){
            $Row[$Field.Groups[1].Value]=[long]$Field.Groups[2].Value
        }
        $Key="$($Row.case)-$($Row.step)"
        if($Found[$Key]){continue}
        if($Row.invalid -or $Row.alive -gt 32768 -or $Row.alive -ne ($Row.spray+$Row.foam+$Row.bubbles) -or
            $Row.wet -lt 1 -or $Row.wet -gt 64*$Row.bricks -or $Row.bricks -gt 2000){throw "Invalid sample $Key"}
        if($Variant -eq 'Dense' -and $Row.bricks -ne 2000){throw "Incomplete dense reference $Key"}
        if($Variant -eq 'NoSecondary' -and $Row.alive){throw "Disabled secondary particles still alive $Key"}
        $Found[$Key]=$true
        if($Variant -eq 'Sparse'){$Expected[$Key]=$Row}
        elseif($Row.hash -ne $Expected[$Key].hash -or $Row.wet -ne $Expected[$Key].wet){throw "FLIP differs $Variant $Key"}
        [pscustomobject]$Row
    }
    foreach($Case in 1..4){foreach($N in 1..12){if(!$Found["$Case-$($N*36)"]){throw "Missing case $Case sample $N in $Variant"}}}
}
$Rows|Export-Csv -LiteralPath "$Out\Audit.csv" -Encoding utf8
$Active=@($Rows|Where-Object variant -eq 'Sparse')
foreach($Field in 'spray','foam','bubbles','landed','surfaced','submerged','expired'){
    if(($Active|Measure-Object -Property $Field -Maximum).Maximum -le 0){throw "No activity for $Field"}
}
$Active|Group-Object case|ForEach-Object {
    [pscustomobject]@{Scenario=$_.Name; Samples=$_.Count; MeanBricks=($_.Group|Measure-Object bricks -Average).Average
        MaxAlive=($_.Group|Measure-Object alive -Maximum).Maximum}
}
