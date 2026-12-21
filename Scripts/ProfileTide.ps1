# Sample four fixed-time scenarios in one DX12 game process without screenshot I/O.
param([string]$EngineRoot='X:\UnrealEngine', [switch]$Dense, [switch]$NoSecondary)
$ErrorActionPreference='Stop'
$Root=if ($env:DCS_DEMO_ROOT) { (Resolve-Path -LiteralPath $env:DCS_DEMO_ROOT).Path } else { 'X:\MyUnreal\DreamComputeShader' }
$Project=(Resolve-Path "$Root\DreamGroundDemo.uproject").Path
$Editor=Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$Out=Join-Path $Root 'Saved\Validation\Tide'
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Schedule=(@(75,153,202,354,561,640,717,846,1009,1082,1164,1278,1496,1581,1667,1792) |
    ForEach-Object {'{0}:ProfileGPU' -f $_}) -join ','
$Name='SparseGPU'
if($Dense){$Name='DenseGPU'}
if($NoSecondary){$Name+='NoSecondary'}
$LogFile="$Out\$Name.log"
$Options=@(
    ('"{0}"' -f $Project),'/DreamComputeShader/Examples/PipelineLab/L_Tide',
    '-game','-dx12','-sm6','-RenderOffscreen','-unattended','-nosplash','-nosound','-nop4',
    '-NoLiveCoding','-NoAutoSave','-Multiprocess','-nocef','-NoScreenMessages','-culture=zh-Hans',
    '-ForceRes','-windowed','-ResX=2560','-ResY=1440','-TideTour','-TideClean',
    '-benchmark','-fps=72','-benchmarkseconds=28','-csvCaptureFrames=1880',
    "-csvExecCmds=$Schedule",
    '-ExecCmds="r.ProfileGPU.ShowUI 0,r.ProfileGPU.TableFormatting 0,r.ProfileGPU.Root *WorldTick*,r.ScreenPercentage 100,r.AntiAliasingMethod 1"',
    ('-abslog="{0}"' -f $LogFile)
)
if($Dense){$Options+='-TideDense'}
if($NoSecondary){$Options+='-TideNoSecondary'}
$Process=Start-Process -FilePath $Editor -WorkingDirectory $Root -ArgumentList $Options -WindowStyle Hidden -Wait -PassThru
if($Process.ExitCode) {throw "UE failed. See $LogFile"}
$Log=Get-Content -Raw -LiteralPath $LogFile
if($Log -match 'Fatal error:|Ensure condition failed|Failed to compile Material|: Error:' -or
   $Log -notmatch 'TIDE_CASE 4') {throw "Review $LogFile"}
$Samples=[regex]::Matches($Log,'(?s)GPU Profile for Frame (\d+) - Graphics.*?Frame Time +: +([0-9.]+)ms(.*?)(?=GPU Profile for Frame |\z)')
$Rows=foreach($Sample in $Samples) {
    $Solve=[regex]::Matches($Sample.Groups[3].Value,'([0-9.]+)ms +Dcs\.Pipeline\.Tide\.solve')
    $Optics=[regex]::Matches($Sample.Groups[3].Value,'([0-9.]+)ms +Dcs\.Pipeline\.Tide\.surface')
    $Frame=[int]$Sample.Groups[1].Value
    if($Solve.Count -ne 1 -or $Optics.Count -ne 1) {throw "Expected one step at frame $Frame"}
    [pscustomobject]@{
        Scenario=1+[Math]::Floor($Frame/470)
        Frame=$Frame
        FrameGPU_ms=[double]$Sample.Groups[2].Value
        FLIP_ms=[double]$Solve[0].Groups[1].Value
        ReconstructionAndLight_ms=[double]$Optics[0].Groups[1].Value
    }
}
if($Samples.Count -ne 16) {throw "Missing GPU samples. See $LogFile"}
$Rows | Export-Csv -LiteralPath "$Out\$Name.csv" -Encoding utf8
$Rows | Format-Table
