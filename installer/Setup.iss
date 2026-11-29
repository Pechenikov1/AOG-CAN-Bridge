; Inno Setup script for AOG CAN Bridge.
; Build all inputs and compile with:
;   installer\Build-InstallerInputs.ps1 -Version 1.2.3 -Compile
; or compile prepared inputs with: iscc Setup.iss /DMyAppVersion=1.2.3
; Inputs (produced by Build-InstallerInputs.ps1, see .github/workflows):
;   ..\AogCanBridge\bin\publish\                 self-contained .NET 8 broker (win-x64)
;   ..\PcanBasicBridgeClient\build\Release\PCANBasic.dll  (the bridge proxy)
;   ..\InnoMakerNativeBridge\build\Release\InnoMakerNativeBridge.dll + InnoMakerUsb2CanLib.dll
;   redist\vc_redist.x64.exe                     Microsoft VC++ 2015-2022 x64 runtime
; Add /DNoInnoMaker for a PCAN-only installer without the InnoMaker inputs.

#ifndef MyAppVersion
  #define MyAppVersion "0.0.0-dev"
#endif

#define PublishDir "..\AogCanBridge\bin\publish"
#define InnoMakerDir "..\InnoMakerNativeBridge\build\Release"
#define VcRedist "redist\vc_redist.x64.exe"

#if !FileExists(AddBackslash(SourcePath) + PublishDir + "\AogCanBridge.exe")
  #error Broker not published. Run installer\Build-InstallerInputs.ps1 first.
#endif

#ifndef NoInnoMaker
  #if !FileExists(AddBackslash(SourcePath) + InnoMakerDir + "\InnoMakerNativeBridge.dll")
    #error InnoMakerNativeBridge.dll missing. Run installer\Build-InstallerInputs.ps1 (or compile with /DNoInnoMaker).
  #endif
  #if !FileExists(AddBackslash(SourcePath) + InnoMakerDir + "\InnoMakerUsb2CanLib.dll")
    #error InnoMakerUsb2CanLib.dll missing. Build the wrapper with -DINNOMAKER_SDK_ROOT (Release).
  #endif
  #if !FileExists(AddBackslash(SourcePath) + VcRedist)
    #error redist\vc_redist.x64.exe missing. Run installer\Build-InstallerInputs.ps1.
  #endif
#endif

[Setup]
AppId={{3A194DDE-99B2-4FCE-80D8-77D2D321B606}
AppName=AOG CAN Bridge
AppVersion={#MyAppVersion}
AppPublisher=AgOpenGPS
AppPublisherURL=https://github.com/MatNav1/AOG-CAN-Bridge
DefaultDirName={autopf}\AOG CAN Bridge
DefaultGroupName=AOG CAN Bridge
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=AogCanBridge-Setup-{#MyAppVersion}
SetupIconFile=..\AogCanBridge\favicon.ico
UninstallDisplayIcon={app}\AogCanBridge.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "polish"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "bulgarian"; MessagesFile: "compiler:Languages\Bulgarian.isl"

[Tasks]
Name: "patchclients"; Description: "Patch AgOpenGPS Virtual Terminal / Task Controller now (they must already be installed; safe to re-run after updating either one)"; GroupDescription: "CAN bridge integration:"
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional shortcuts:"; Flags: unchecked
Name: "autostart"; Description: "Start AOG CAN Bridge automatically (minimized) when Windows starts"; GroupDescription: "Startup:"; Flags: unchecked
#ifndef NoInnoMaker
Name: "innomaker"; Description: "InnoMaker USB2CAN-C adapter support (also installs or updates the Microsoft Visual C++ 2015-2022 x64 runtime)"; GroupDescription: "CAN adapters:"
#endif

[InstallDelete]
; Left over from the .NET Framework 4.8 builds (v0.2.0 and older).
Type: files; Name: "{app}\AogCanBridge.exe.config"

[Files]
; Self-contained .NET 8 broker: exe, AogCanBridge.dll, runtime, Languages\*.lang.
Source: "{#PublishDir}\*"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
#ifndef NoInnoMaker
; Loaded by the broker only when the InnoMaker adapter is selected.
Source: "{#InnoMakerDir}\InnoMakerNativeBridge.dll"; DestDir: "{app}"; Flags: ignoreversion; Tasks: innomaker
Source: "{#InnoMakerDir}\InnoMakerUsb2CanLib.dll"; DestDir: "{app}"; Flags: ignoreversion; Tasks: innomaker
Source: "{#VcRedist}"; DestDir: "{tmp}"; Flags: deleteafterinstall; Tasks: innomaker
#endif
Source: "..\Vendor\PCANBasic.dll"; DestDir: "{app}\Vendor"; Flags: ignoreversion
Source: "..\PcanBasicBridgeClient\build\Release\PCANBasic.dll"; DestDir: "{app}\Proxy"; Flags: ignoreversion
Source: "..\Install-Bridge.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\Restore-DirectPcan.ps1"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\AOG CAN Bridge"; Filename: "{app}\AogCanBridge.exe"
Name: "{group}\Uninstall AOG CAN Bridge"; Filename: "{uninstallexe}"
Name: "{autodesktop}\AOG CAN Bridge"; Filename: "{app}\AogCanBridge.exe"; Tasks: desktopicon
Name: "{commonstartup}\AOG CAN Bridge"; Filename: "{app}\AogCanBridge.exe"; Parameters: "--autostart --minimized"; Tasks: autostart

[Run]
#ifndef NoInnoMaker
; Does nothing if the same or a newer runtime is already installed.
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing Microsoft Visual C++ runtime..."; Flags: waituntilterminated; Tasks: innomaker
#endif
Filename: "{app}\AogCanBridge.exe"; Description: "Launch AOG CAN Bridge"; Flags: nowait postinstall skipifsilent

[Code]
// The patch/restore scripts are run from here (rather than [Run] /
// [UninstallRun]) so their log can be shown afterward - running them
// runhidden left no visible sign of what they did or didn't do.
function RunPowerShellScript(const ScriptFileName: string; var ResultCode: Integer): Boolean;
var
  ScriptPath, Params: string;
begin
  ScriptPath := ExpandConstant('{app}\' + ScriptFileName);
  Params := Format('-NoProfile -ExecutionPolicy Bypass -File "%s"', [ScriptPath]);
  Result := Exec('powershell.exe', Params, '', SW_SHOW, ewWaitUntilTerminated, ResultCode);
end;

procedure ShowScriptLog(const LogFileName, HeadingText: string; ExecOk: Boolean; ResultCode: Integer);
var
  LogPath, LogText: string;
  LogLines: TArrayOfString;
  I: Integer;
  BoxStyle: TMsgBoxType;
begin
  LogPath := ExpandConstant('{app}\' + LogFileName);
  if not ExecOk then
  begin
    MsgBox(HeadingText + #13#10#13#10 +
      'Could not start powershell.exe.', mbError, MB_OK);
    Exit;
  end;

  LogText := '';
  if FileExists(LogPath) then
  begin
    if LoadStringsFromFile(LogPath, LogLines) then
      for I := 0 to GetArrayLength(LogLines) - 1 do
        LogText := LogText + LogLines[I] + #13#10;
  end;
  if LogText = '' then
    LogText := '(no log file was produced: ' + LogPath + ')';

  if ResultCode = 0 then
    BoxStyle := mbInformation
  else
    BoxStyle := mbError;
  MsgBox(HeadingText + ' (exit code ' + IntToStr(ResultCode) + '):' + #13#10#13#10 +
    LogText, BoxStyle, MB_OK);
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ResultCode: Integer;
  ExecOk: Boolean;
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('patchclients') then
  begin
    ExecOk := RunPowerShellScript('Install-Bridge.ps1', ResultCode);
    ShowScriptLog('Install-Bridge.log', 'AOG CAN Bridge - patch result', ExecOk, ResultCode);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  ResultCode: Integer;
  ExecOk: Boolean;
begin
  if CurUninstallStep = usUninstall then
  begin
    ExecOk := RunPowerShellScript('Restore-DirectPcan.ps1', ResultCode);
    ShowScriptLog('Restore-DirectPcan.log', 'AOG CAN Bridge - restore result', ExecOk, ResultCode);
  end;
end;
