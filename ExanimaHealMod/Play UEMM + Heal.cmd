@echo off
setlocal
set "HEAL_DIR=%~dp0"
set "WATCHER=%HEAL_DIR%bin\heal_watcher.exe"
set "CONFIG=%HEAL_DIR%bin\config.json"
set "COOP=%HEAL_DIR%..\Exanima Co-op.exe"

if not exist "%WATCHER%" (
    echo Missing %WATCHER%
    echo Build the project first: cmake --build build --config Release
    pause
    exit /b 1
)
if not exist "%CONFIG%" (
    echo Missing %CONFIG%
    pause
    exit /b 1
)
if not exist "%COOP%" (
    echo Missing "%COOP%"
    pause
    exit /b 1
)

start "" /min "%WATCHER%" --coop --watch
start "" "%COOP%"
endlocal
