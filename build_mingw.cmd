@echo off
setlocal
pushd "%~dp0"
cmake -S . -B build/gui -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
if errorlevel 1 goto fail
cmake --build build/gui --parallel
if errorlevel 1 goto fail
echo Built build\gui\bmd-output.exe and build\gui\app\bmd-output-engine.dll
popd
exit /b 0
:fail
popd
exit /b 1
