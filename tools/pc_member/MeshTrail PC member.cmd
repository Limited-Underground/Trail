@echo off
rem Test tool (D-373): opens the MeshTrail PC member page in the browser. Close this window to stop it.
cd /d "%~dp0..\.."
python tools\pc_member gui
if errorlevel 1 pause
