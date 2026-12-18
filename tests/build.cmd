@echo off
rem Builds and runs the core tests (no MFC needed). Run from any folder.
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set OUT=%~dp0..\build\tests
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++20 /EHsc /W4 /MT /Fo"%OUT%\\" /Fe"%OUT%\core_tests.exe" "%~dp0core_tests.cpp" "%~dp0..\src\core\Layout.cpp" "%~dp0..\src\core\SnapEngine.cpp" "%~dp0..\src\core\PositionCache.cpp" || exit /b 1
"%OUT%\core_tests.exe"
