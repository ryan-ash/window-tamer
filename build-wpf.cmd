@echo off
rem Builds build\wpf\WindowTamer.exe: WPF on .NET 10, framework-dependent single file (needs the .NET 10 Desktop Runtime).
setlocal
dotnet run --project "%~dp0net\WindowTamer.Core.Tests" -c Release || exit /b 1
dotnet publish "%~dp0net\WindowTamer\WindowTamer.csproj" -c Release -r win-x64 --self-contained false -p:PublishSingleFile=true -p:DebugType=none -o "%~dp0build\wpf" --nologo -v:q || exit /b 1
for %%F in ("%~dp0build\wpf\WindowTamer.exe") do echo %%~fF  %%~zF bytes
