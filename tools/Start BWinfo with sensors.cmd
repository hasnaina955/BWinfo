@echo off
setlocal
pushd "%~dp0" || exit /b 1
if not exist "provider\BWinfoSensors.exe" goto missing
if not exist "bwinfo.exe" goto missing
rem Start the dashboard with the caller's normal permissions.
start "" "%~dp0bwinfo.exe"
rem Only the optional sensor console needs administrator access.
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command "$ErrorActionPreference='Stop'; if (!(Get-Process -Name BWinfoSensors -ErrorAction SilentlyContinue)) { $dir = (Resolve-Path -LiteralPath '.\provider').Path; Start-Process -WorkingDirectory $dir -FilePath (Join-Path $dir 'BWinfoSensors.exe') -Verb RunAs }"
if errorlevel 1 echo Sensor helper unavailable. The regular dashboard still works.
popd
exit /b 0
:missing
echo This launcher needs bwinfo.exe and the optional provider folder.
echo See docs\sensor-sources.md for setup, or open bwinfo.exe on its own.
popd
pause
exit /b 1
