@echo off
setlocal
cd /d "%~dp0"
call StartCamera.cmd --choose %*
exit /b %errorlevel%
