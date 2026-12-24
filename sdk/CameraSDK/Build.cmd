@echo off
setlocal
pushd "%~dp0"
python -X utf8 tools\build.py
set "rc=%ERRORLEVEL%"
popd
if not "%rc%"=="0" echo Build failed. See the output above.
pause
exit /b %rc%
