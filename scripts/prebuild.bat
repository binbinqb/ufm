@echo off
cd /d %~dp0
python prebuild.py
if %errorlevel% neq 0 (
    echo Python script failed with error code %errorlevel%
    exit /b %errorlevel%
)
