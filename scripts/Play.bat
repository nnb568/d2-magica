@echo off
setlocal
cd /d "%~dp0"
findstr /i /r "^Param=.*-direct" "%~dp0PlugY.ini" >nul 2>&1
if not errorlevel 1 findstr /i /r "^Param=.*-txt" "%~dp0PlugY.ini" >nul 2>&1
if errorlevel 1 (
  start "" /D "%~dp0" "%~dp0PlugY.exe" -3dfx -direct -txt %*
) else (
  start "" /D "%~dp0" "%~dp0PlugY.exe" %*
)
endlocal
