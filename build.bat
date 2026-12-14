@echo off
setlocal
rem Native MSVC build only. No MinGW/MSYS/UCRT toolchains.
set "VCVARS=E:\Visual Studio\Product\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
  echo vcvars64.bat not found at %VCVARS%
  exit /b 1
)
call "%VCVARS%"
cd /d "%~dp0"
cmake -S . -B build
if errorlevel 1 exit /b 1
cmake --build build --config Release --parallel
if errorlevel 1 exit /b 1
echo.
echo Built: %~dp0build\Release\TCClone.exe
