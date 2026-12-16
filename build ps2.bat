@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "CMAKE_EXE=C:\Program Files\CMake\bin\cmake.exe"
if not exist "%CMAKE_EXE%" (
    echo ERROR: Native Windows CMake was not found at "%CMAKE_EXE%".
    exit /b 1
)

if /I "%~1"=="clean" (
    if exist "build\ps2-release" rmdir /s /q "build\ps2-release"
)

"%CMAKE_EXE%" --preset ps2-release
if errorlevel 1 exit /b 1

"%CMAKE_EXE%" --build --preset ps2-release --parallel
if errorlevel 1 exit /b 1

echo Build finished successfully.
