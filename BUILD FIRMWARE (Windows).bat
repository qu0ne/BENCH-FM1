@echo off
rem BENCH for the FM-1: builds the firmware on this Windows PC, in WSL's Ubuntu. Double-click this file.
title BENCH for the FM-1 - building the firmware
cd /d "%~dp0"
echo === BENCH for the FM-1: building the firmware ===
echo.

if not exist "%~dp0build.sh" (
  echo This folder is still inside its zip file.
  echo Close this window, right-click the zip, choose "Extract All...", then run the .bat in the extracted folder.
  echo.
  pause
  exit /b 1
)

set "DISTRO="
for %%N in (Ubuntu-24.04 Ubuntu Ubuntu-22.04) do (
  if not defined DISTRO (
    wsl -d %%N -u root -- true >nul 2>&1 && set "DISTRO=%%N"
  )
)
if not defined DISTRO (
  echo Ubuntu was not found in WSL. Open Terminal and run:  wsl --install -d Ubuntu-24.04
  echo then run this file again.
  echo.
  pause
  exit /b 1
)
echo Using WSL's %DISTRO%.
echo.

if exist "output\" del /q "output\*.fwsc" >nul 2>&1
wsl -d %DISTRO% -u root -- bash -c "set -o pipefail; BENCH_CACHE=/root/bench-cache bash ./build.sh 2>&1 | tee build-log.txt"
set "RC=%errorlevel%"

if "%RC%"=="0" if exist "output\*.fwsc" (
  echo.
  echo Done. Your firmware:
  dir /b "output\*.fwsc"
  start "" explorer "%~dp0output"
  echo.
  pause
  exit /b 0
)
echo.
echo The build did not finish ^(code %RC%^). Look at build-log.txt in this folder,
echo or select all the text in this window and copy it.
echo.
pause
exit /b 1
