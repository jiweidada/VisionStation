@echo off
setlocal
pushd "%~dp0"
python -X utf8 tools\build.py
set "result=%ERRORLEVEL%"
popd
pause
exit /b %result%
