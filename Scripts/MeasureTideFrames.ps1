# Continuous wall-clock pacing test, without a fixed benchmark delta or screenshots.
param([string]$EngineRoot='X:\UnrealEngine',
      [ValidateSet('Paced','Unpaced','Target120')] [string]$Mode='Paced',
      [int]$Frames=0)
$ErrorActionPreference='Stop'
$Root=if ($env:DCS_DEMO_ROOT) { (Resolve-Path -LiteralPath $env:DCS_DEMO_ROOT).Path } else { 'X:\MyUnreal\DreamComputeShader' }
$Project=(Resolve-Path "$Root\DreamGroundDemo.uproject").Path
$Editor=Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$Out=Join-Path $Root 'Saved\Validation\Tide'
New-Item -ItemType Directory -Force -Path $Out|Out-Null
$Limit=if($Mode -eq 'Target120'){120}else{0}
if(!$Frames){$Frames=if($Limit){6900}else{21500}}
$LogFile="$Out\$Mode.log"
$Options=@(
    ('"{0}"' -f $Project),'/DreamComputeShader/Examples/PipelineLab/L_Tide',
    '-game','-dx12','-sm6','-RenderOffscreen','-unattended','-nosplash','-nosound','-nop4',
    '-NoLiveCoding','-NoAutoSave','-Multiprocess','-nocef','-NoScreenMessages','-culture=zh-Hans',
    '-ForceRes','-windowed','-ResX=2560','-ResY=1440','-TideTour','-TideClean',
    "-csvCaptureFrames=$Frames",'-ExitAfterCsvProfiling','-NoVSync',
    ('-ExecCmds="r.VSync 0,r.DynamicRes.OperationMode 0,r.AntiAliasingMethod 1,r.ScreenPercentage 100,t.MaxFPS {0}"' -f $Limit),
    ('-abslog="{0}"' -f $LogFile)
)
if($Mode -eq 'Unpaced'){$Options+='-TideUnpaced'}
$Process=Start-Process -FilePath $Editor -WorkingDirectory $Root -ArgumentList $Options -WindowStyle Hidden -Wait -PassThru
if ($Process.ExitCode) {throw "UE failed. See $LogFile"}
$Log=Get-Content -Raw -LiteralPath $LogFile
if($Log -match 'Fatal error:|Ensure condition failed|Failed to compile Material|: Error:'){throw "Review $LogFile"}
$Capture=[regex]::Match($Log,'Writing CSV to file : (.+?\.csv)\s*[\r\n]')
if(!$Capture.Success){throw "No CSV in $LogFile"}
$Csv=(Resolve-Path -LiteralPath (Join-Path "$EngineRoot\Engine\Binaries\Win64" $Capture.Groups[1].Value)).Path
python.exe "$PSScriptRoot\SummarizeTide.py" $LogFile $Csv
if($LASTEXITCODE){throw "Could not parse capture $Csv"}
