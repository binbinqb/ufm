@echo off
cd /d "%~dp0"
python -m can_dbc gui
if errorlevel 1 pause
