@echo off
setlocal
if not defined DCS_DEMO_ROOT set "DCS_DEMO_ROOT=X:\MyUnreal\DreamComputeShader"
for %%I in ("%DCS_DEMO_ROOT%\DreamGroundDemo.uproject") do set "DEMO=%%~fI"
set "UE=X:\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%DEMO%" exit /b 1
if not exist "%UE%" exit /b 1
set "MODE=-LogisticsCompare"
if /I "%~1"=="cpu" set "MODE="
set "COUNT=4096"
if /I "%~1"=="large" set "COUNT=65536"
start "Dream Logistics" "%UE%" "%DEMO%" "/Engine/Maps/Entry?game=/Script/DreamComputeShaderExamples.DreamLogisticsMode" -game -dx12 -sm6 -windowed -ResX=1440 -ResY=810 -LogisticsSites=%COUNT% %MODE% -ExecCmds="t.MaxFPS 120"
