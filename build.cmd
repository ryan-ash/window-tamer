@echo off
rem Builds build\Release\WindowTamer.exe (single file, static MFC + CRT). Needs VS with the C++ MFC component.
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
msbuild "%~dp0WindowTamer.sln" /p:Configuration=Release /p:Platform=x64 /m /nologo /v:minimal || exit /b 1
for %%F in ("%~dp0build\Release\WindowTamer.exe") do echo %%~fF  %%~zF bytes
