@echo off
setlocal
cd /d "%~dp0"

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build.ps1" -Profile dev -InstallToGame
set "BUILD_EXIT=%ERRORLEVEL%"

if "%BUILD_EXIT%"=="0" (
    echo Build completed successfully.
) else (
    echo Build failed with exit code %BUILD_EXIT%.
)
pause
exit /b %BUILD_EXIT%
