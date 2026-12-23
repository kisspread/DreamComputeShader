@echo off
setlocal
if not defined DCS_DEMO_ROOT for /f "delims=" %%I in ('git -C "%~dp0.." config --local --get dcs.demoRoot 2^>nul') do set "DCS_DEMO_ROOT=%%I"
if not defined DCS_DEMO_ROOT exit /b 2
if not defined DCS_ENGINE_ROOT for %%I in ("%~dp0../../../../..") do set "DCS_ENGINE_ROOT=%%~fI"
for %%I in ("%DCS_DEMO_ROOT%\DreamGroundDemo.uproject") do set "PROJECT=%%~fI"
set "EDITOR=%DCS_ENGINE_ROOT%\Engine\Binaries\Win64\UnrealEditor.exe"
if not exist "%EDITOR%" exit /b 1
if exist "%DCS_DEMO_ROOT%\Scripts\EnsureDemoEditor.ps1" (
    pwsh.exe -NoProfile -NonInteractive -File "%DCS_DEMO_ROOT%\Scripts\EnsureDemoEditor.ps1" -EngineRoot "%DCS_ENGINE_ROOT%"
    if errorlevel 1 exit /b 1
)
if not exist "%PROJECT%" exit /b 1
set "RUN=-game -windowed -ResX=1440 -ResY=810 -NoScreenMessages"
set "MODE=%RUN% -TideTour"
if /I "%~1"=="play" set "MODE=%RUN%"
if /I "%~1"=="slosh" set "MODE=%RUN% -TideSlosh"
if /I "%~1"=="edit" set "MODE="
start "Tide" "%EDITOR%" "%PROJECT%" /DreamComputeShader/Examples/PipelineLab/L_Tide -dx12 -sm6 -culture=zh-Hans %MODE% -ExecCmds="r.AntiAliasingMethod 1,r.ScreenPercentage 100,t.MaxFPS 120"
