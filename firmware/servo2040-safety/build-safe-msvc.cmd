@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b %errorlevel%
"C:\Users\rober\AppData\Local\Microsoft\WinGet\Packages\Kitware.CMake_Microsoft.Winget.Source_8wekyb3d8bbwe\cmake-4.4.4-windows-x86_64\bin\cmake.exe" -G Ninja -S "C:\Users\rober\Documents\Projects\spooder\firmware\servo2040-safety" -B "C:\Users\rober\Documents\Projects\spooder\firmware\servo2040-safety\build-safe-msvc" -DPICO_BOARD=pico -DPICO_SDK_PATH=C:/Users/rober/Documents/Projects/spooder/firmware/servo2040-safety/build-safe-ninja/_deps/pico_sdk-src -DPICO_TOOLCHAIN_PATH=C:/Users/rober/.platformio/packages/toolchain-gccarmnoneeabi -DCMAKE_MAKE_PROGRAM=C:/Users/rober/.platformio/packages/tool-ninja/ninja.exe
if errorlevel 1 exit /b %errorlevel%
"C:\Users\rober\AppData\Local\Microsoft\WinGet\Packages\Kitware.CMake_Microsoft.Winget.Source_8wekyb3d8bbwe\cmake-4.4.4-windows-x86_64\bin\cmake.exe" --build "C:\Users\rober\Documents\Projects\spooder\firmware\servo2040-safety\build-safe-msvc" -j 4
