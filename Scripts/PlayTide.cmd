@echo off
setlocal
if not defined DCS_DEMO_ROOT set "DCS_DEMO_ROOT=X:\MyUnreal\DreamComputeShader"
for %%I in ("%DCS_DEMO_ROOT%\DreamGroundDemo.uproject") do set "PROJECT=%%~fI"
set "EDITOR=X:\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%EDITOR%" exit /b 1
if not exist "%PROJECT%" exit /b 1
set "RUN=-game -windowed -ResX=1440 -ResY=810 -NoScreenMessages"
set "MODE=%RUN% -TideTour"
if /I "%~1"=="play" set "MODE=%RUN%"
if /I "%~1"=="edit" set "MODE="
start "Tide" "%EDITOR%" "%PROJECT%" /DreamComputeShader/Examples/PipelineLab/L_Tide -dx12 -sm6 -culture=zh-Hans %MODE% -ExecCmds="r.AntiAliasingMethod 1,r.ScreenPercentage 100,t.MaxFPS 120"
