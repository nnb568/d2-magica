@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
set "RC=%ERRORLEVEL%"
set "NONINT=0"
for %%A in (%*) do (
  if /I "%%~A"=="-NonInteractive" set "NONINT=1"
)
if "%NONINT%"=="0" pause
endlocal & exit /b %RC%
