@echo off
rem Build and run the host logic test with MSVC.
rem Run this file from a "Developer Command Prompt for VS", or set VCVARS
rem to the full path of vcvars64.bat.
setlocal
cd /d "%~dp0"
where cl >nul 2>nul
if errorlevel 1 (
  if not defined VCVARS set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
)
where cl >nul 2>nul
if errorlevel 1 call "%VCVARS%" >nul
cl /nologo /std:c++17 /EHsc /W3 /utf-8 /I stub /I ..\.. test.cpp /Fe:test.exe
if errorlevel 1 exit /b 1
"%~dp0test.exe"
