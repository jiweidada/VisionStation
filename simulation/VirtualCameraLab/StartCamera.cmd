@echo off
setlocal
cd /d "%~dp0"
if not exist "build\VirtualCamera.exe" (
    python build.py
    if errorlevel 1 goto failed
)
python -X utf8 run.py --visible %*
if errorlevel 1 goto failed
exit /b 0
:failed
echo Camera startup failed. Check the output above.
pause
exit /b 1
