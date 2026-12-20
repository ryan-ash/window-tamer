; WindowTamer installer. Built by build-installer.cmd (pass /DAppVersion=x.y.z).
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{6B1D3F0A-58E2-4C7B-9A41-57A3D2C9E0B4}
AppName=WindowTamer
AppVersion={#AppVersion}
AppPublisher=Ryan Ash
AppPublisherURL=https://github.com/ryan-ash/window-tamer
DefaultDirName={localappdata}\Programs\WindowTamer
PrivilegesRequired=lowest
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=yes
DisableWelcomePage=yes
DisableFinishedPage=yes
UsePreviousAppDir=yes
; no AppMutex: the code below closes the app instead of nagging
CloseApplications=no
UninstallDisplayIcon={app}\WindowTamer.exe
OutputDir=..\build\installer
OutputBaseFilename=WindowTamer-Setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
SetupIconFile=..\res\WindowTamer.ico

[Files]
Source: "..\build\installer\stage\WindowTamer.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "redist\windowsdesktop-runtime-win-x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall; Check: NeedsRuntime

[Tasks]
Name: "startup"; Description: "Start WindowTamer with Windows"

[Icons]
Name: "{userprograms}\WindowTamer"; Filename: "{app}\WindowTamer.exe"

[Run]
Filename: "{tmp}\windowsdesktop-runtime-win-x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing .NET 10 Desktop Runtime..."; Flags: waituntilterminated; Check: NeedsRuntime
Filename: "{app}\WindowTamer.exe"; Flags: nowait runasoriginaluser

[UninstallRun]
Filename: "{sys}\taskkill.exe"; Parameters: "/f /im WindowTamer.exe"; Flags: runhidden; RunOnceId: "KillApp"

[Registry]
; Only drop the autostart entry on uninstall; settings and %APPDATA% data stay.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "WindowTamer"; Flags: uninsdeletevalue dontcreatekey

[Code]
function OpenEventW(Access: Cardinal; Inherit: Boolean; Name: String): THandle; external 'OpenEventW@kernel32.dll stdcall';
function SetEvent(H: THandle): Boolean; external 'SetEvent@kernel32.dll stdcall';
function CloseHandle(H: THandle): Boolean; external 'CloseHandle@kernel32.dll stdcall';

var RuntimeChecked, RuntimeMissing: Boolean;

function NeedsRuntime: Boolean;
var F: TFindRec;
begin
  if not RuntimeChecked then begin
    RuntimeChecked := True;
    RuntimeMissing := True;
    if FindFirst(ExpandConstant('{commonpf64}\dotnet\shared\Microsoft.WindowsDesktop.App\10.*'), F) then begin
      RuntimeMissing := False;
      FindClose(F);
    end;
  end;
  Result := RuntimeMissing;
end;

const RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
var WantStartup: Boolean;

// Startup is on for a fresh install; an update keeps whatever the app's toggle last set.
procedure DecideStartup;
begin
  WantStartup := not RegKeyExists(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{6B1D3F0A-58E2-4C7B-9A41-57A3D2C9E0B4}_is1')
                 or RegValueExists(HKCU, RunKey, 'WindowTamer');
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpSelectTasks then
    if WantStartup then WizardSelectTasks('startup') else WizardSelectTasks('!startup');
end;

// Same value the app's own "Start with Windows" toggle writes (WinUtil.SetStartupEnabled).
procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep <> ssPostInstall then exit;
  if not WizardSilent then WantStartup := WizardIsTaskSelected('startup');
  if WantStartup then
    RegWriteStringValue(HKCU, RunKey, 'WindowTamer', '"' + ExpandConstant('{app}\WindowTamer.exe') + '"')
  else
    RegDeleteValue(HKCU, RunKey, 'WindowTamer');
end;

// Close a running copy: ask it nicely via the quit event (0.5+), then force it (0.4 and older).
procedure CloseRunningApp;
var H: THandle; I, Code: Integer;
begin
  if not CheckForMutexes('WindowTamer.SingleInstance') then exit;
  H := OpenEventW($0002, False, 'WindowTamer.Quit');  // EVENT_MODIFY_STATE
  if H <> 0 then begin
    SetEvent(H);
    CloseHandle(H);
    for I := 1 to 30 do begin
      if not CheckForMutexes('WindowTamer.SingleInstance') then exit;
      Sleep(100);
    end;
  end;
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/f /im WindowTamer.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Sleep(300);
end;

function InitializeSetup: Boolean;
begin
  DecideStartup;
  CloseRunningApp;
  Result := True;
end;

function InitializeUninstall: Boolean;
begin
  CloseRunningApp;
  Result := True;
end;

