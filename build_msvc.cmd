@echo off
setlocal
pushd "%~dp0"
cmake -S . -B build/gui-msvc -A x64 -DBUILD_TESTING=OFF
if errorlevel 1 goto fail
cmake --build build/gui-msvc --config Release --parallel
if errorlevel 1 goto fail
echo Built build\gui-msvc\Release\bmd-output.exe
popd
exit /b 0
:fail
popd
exit /b 1
