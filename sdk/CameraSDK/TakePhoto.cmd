@echo off
setlocal
pushd "%~dp0"
set "sample=dist\bin\CameraSample.exe"
if not exist "%sample%" set "sample=bin\CameraSample.exe"
if not exist "%sample%" (
  echo Please build the Camera SDK first.
  popd
  pause
  exit /b 1
)
if not exist captures mkdir captures
set "photo=captures\shot-%RANDOM%-%RANDOM%.bmp"
"%sample%" shot 127.0.0.1 "%photo%"
set "rc=%ERRORLEVEL%"
if "%rc%"=="0" echo Saved to "%CD%\%photo%"
popd
pause
exit /b %rc%
