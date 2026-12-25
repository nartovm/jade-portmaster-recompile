@echo off
setlocal
title Prince of Persia: The Sands of Time for the R36S
cd /d "%~dp0"
if not exist "python\python.exe" goto packed
if not exist "engine\engine.json" goto packed
"python\python.exe" -X utf8 "windows\build.py" %1
set code=%errorlevel%
echo.
pause
exit /b %code%
:packed
echo Unpack the whole archive first: right click on it, Extract All.
echo Then start build.bat in the unpacked folder.
echo.
pause
exit /b 1
