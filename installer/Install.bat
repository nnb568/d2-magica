@echo off
setlocal
set "NONINT=0"
:argloop
if "%~1"=="" goto :argdone
if /I "%~1"=="-NonInteractive" set "NONINT=1"
shift
goto :argloop
:argdone
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
set "RC=%ERRORLEVEL%"
if "%NONINT%"=="0" pause
endlocal & exit /b %RC%
