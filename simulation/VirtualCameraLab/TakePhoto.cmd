@echo off
setlocal
cd /d "%~dp0"
if not exist "build\CameraProbe.exe" (
    python build.py --only client
    if errorlevel 1 goto failed
)
python -X utf8 capture.py %*
if errorlevel 1 goto failed
pause
exit /b 0
:failed
echo Capture failed. Start StartCamera.cmd and wait until the camera is ready.
pause
exit /b 1
