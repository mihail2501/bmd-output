@echo off
setlocal
pushd "%~dp0"
set "BMD_DEVICE=0"
if not "%~1"=="" set "BMD_DEVICE=%~1"
if not exist diagnostics mkdir diagnostics
bmd-output-cli.exe --version >diagnostics\version.txt 2>&1
bmd-output-cli.exe devices >diagnostics\devices.txt 2>&1
bmd-output-cli.exe modes --device "%BMD_DEVICE%" --all >diagnostics\modes.txt 2>&1
echo Diagnostic command output is in the diagnostics folder.
echo Device index: %BMD_DEVICE%
echo This script does not start output or change device routing.
popd
exit /b 0
