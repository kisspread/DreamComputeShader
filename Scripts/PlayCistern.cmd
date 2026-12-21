@echo off
setlocal
if not defined DCS_DEMO_ROOT set "DCS_DEMO_ROOT=X:\MyUnreal\DreamComputeShader"
for %%I in ("%DCS_DEMO_ROOT%\DreamGroundDemo.uproject") do set "DEMO=%%~fI"
set "UE=X:\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%DEMO%" exit /b 1
if not exist "%UE%" exit /b 1
set "LEVEL=/DreamComputeShader/Examples/PipelineLab/L_Cistern"
set "GAME=-game -windowed -ResX=1440 -ResY=810 -ExecCmds="t.MaxFPS 120""
set "MODE=%GAME% -CisternDemo"
if /I "%~1"=="play" set "MODE=%GAME%"
if /I "%~1"=="bank" set "MODE=%GAME% -CisternCount=20 -CisternOpen"
if /I "%~1"=="spill" set "MODE=%GAME% -CisternBypass -CisternOpen"
if /I "%~1"=="edit" set "MODE="
start "Cistern" "%UE%" "%DEMO%" %LEVEL% -dx12 -sm6 %MODE%
