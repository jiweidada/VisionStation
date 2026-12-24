@echo off
setlocal
if not exist "%~dp0dist\CameraViewer.exe" (
    echo Run Build.cmd first.
    pause
    exit /b 1
)
start "" "%~dp0dist\CameraViewer.exe"
