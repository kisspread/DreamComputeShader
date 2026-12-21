@echo off
setlocal
if not defined DCS_DEMO_ROOT set "DCS_DEMO_ROOT=X:\MyUnreal\DreamComputeShader"
for %%I in ("%DCS_DEMO_ROOT%\DreamGroundDemo.uproject") do set "DEMO=%%~fI"
set "UE=X:\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%DEMO%" exit /b 1
if not exist "%UE%" exit /b 1
set "LEVEL=/DreamComputeShader/Examples/PipelineLab/L_TorchFlow"
set "MODE=-game -TorchDemo -windowed -ResX=900 -ResY=900"
if /I "%~1"=="edit" set "MODE="
if /I "%~1"=="grid" set "MODE=-game -TorchGrid -windowed -ResX=900 -ResY=900"
if /I "%~1"=="play" set "MODE=-game -windowed -ResX=900 -ResY=900"
start "TorchFlow" "%UE%" "%DEMO%" %LEVEL% -dx12 -sm6 %MODE%
