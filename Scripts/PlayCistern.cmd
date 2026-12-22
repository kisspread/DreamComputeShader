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
set "LEVEL=/DreamComputeShader/Examples/PipelineLab/L_Cistern"
set "GAME=-game -windowed -ResX=1440 -ResY=810 -ExecCmds="t.MaxFPS 120""
set "MODE=%GAME% -CisternDemo"
if /I "%~1"=="play" set "MODE=%GAME%"
if /I "%~1"=="bank" set "MODE=%GAME% -CisternCount=20 -CisternOpen"
if /I "%~1"=="spill" set "MODE=%GAME% -CisternBypass -CisternOpen"
if /I "%~1"=="edit" set "MODE="
start "Cistern" "%UE%" "%DEMO%" %LEVEL% -dx12 -sm6 %MODE%
