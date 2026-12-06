@echo off
setlocal
cd /d "%~dp0"

if "%~1"=="" (
    python "%~dp0.agents\workflow\scripts\version_build.py" --help
    exit /b
)

python "%~dp0.agents\workflow\scripts\version_build.py" %*
set "BUILD_EXIT=%ERRORLEVEL%"

if "%BUILD_EXIT%"=="0" (
    echo Build completed successfully.
) else (
    echo Build failed with exit code %BUILD_EXIT%.
)
pause
exit /b %BUILD_EXIT%
