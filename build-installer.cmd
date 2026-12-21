@echo off
rem Builds build\installer\WindowTamer-Setup-<version>.exe (Inno Setup 6, .NET 10 Desktop Runtime downloaded by setup when missing).
setlocal
dotnet run --project "%~dp0net\WindowTamer.Core.Tests" -c Release || exit /b 1
dotnet publish "%~dp0net\WindowTamer\WindowTamer.csproj" -c Release -r win-x64 --self-contained false -p:PublishSingleFile=true -p:DebugType=none -o "%~dp0build\installer\stage" --nologo -v:q || exit /b 1
for /f "usebackq delims=" %%V in (`powershell -NoProfile -Command "([xml](Get-Content '%~dp0net\WindowTamer\WindowTamer.csproj')).Project.PropertyGroup.Version | ? { $_ } | select -First 1"`) do set "VER=%%V"
set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
"%ISCC%" /Q /DAppVersion=%VER% "%~dp0installer\WindowTamer.iss" || exit /b 1
for %%F in ("%~dp0build\installer\WindowTamer-Setup-%VER%.exe") do echo %%~fF  %%~zF bytes
