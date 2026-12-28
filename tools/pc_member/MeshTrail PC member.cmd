@echo off
rem Test tool (D-373): opens the MeshTrail PC member page in the browser. Close this window to stop it.
title MeshTrail PC member (test) - close this window to stop
cd /d "%~dp0..\.."
where python >nul 2>nul || goto nopython
python -c "import sys; sys.exit(0)" >nul 2>nul || goto nopython
python -c "import bleak, winrt" >nul 2>nul || goto nopackages
python tools\pc_member gui
if errorlevel 1 pause
exit /b
:nopython
echo This PC has no Python, which this test tool needs.
echo Install it from python.org with "Add python.exe to PATH" on, then start this again.
pause
exit /b 1
:nopackages
echo Python on this PC lacks the Bluetooth packages this test tool needs.
echo tools\pc_member\README.md lists them under "Setup".
pause
exit /b 1
