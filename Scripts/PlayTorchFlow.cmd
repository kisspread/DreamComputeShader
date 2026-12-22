@echo off
setlocal
if not defined DCS_DEMO_ROOT for /f "delims=" %%I in ('git -C "%~dp0.." config --local --get dcs.demoRoot 2^>nul') do set "DCS_DEMO_ROOT=%%I"
if not defined DCS_DEMO_ROOT exit /b 2
if not defined DCS_ENGINE_ROOT for %%I in ("%~dp0../../../../..") do set "DCS_ENGINE_ROOT=%%~fI"
for %%I in ("%DCS_DEMO_ROOT%\DreamGroundDemo.uproject") do set "DEMO=%%~fI"
set "UE=%DCS_ENGINE_ROOT%\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%DEMO%" exit /b 1
if not exist "%UE%" exit /b 1
if exist "%DCS_DEMO_ROOT%\Scripts\EnsureDemoEditor.ps1" (
    pwsh.exe -NoProfile -NonInteractive -File "%DCS_DEMO_ROOT%\Scripts\EnsureDemoEditor.ps1" -EngineRoot "%DCS_ENGINE_ROOT%"
    if errorlevel 1 exit /b 1
)
set "LEVEL=/DreamComputeShader/Examples/PipelineLab/L_TorchFlow"
set "MODE=-game -TorchDemo -windowed -ResX=900 -ResY=900"
if /I "%~1"=="edit" set "MODE="
if /I "%~1"=="grid" set "MODE=-game -TorchGrid -windowed -ResX=900 -ResY=900"
if /I "%~1"=="play" set "MODE=-game -windowed -ResX=900 -ResY=900"
start "TorchFlow" "%UE%" "%DEMO%" %LEVEL% -dx12 -sm6 %MODE%
