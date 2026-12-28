; Local per-user candidate. Do not register the stable application's
; protocol handlers, startup command or Device Sync firewall rule.
#define Binary "SnapTray-Longshot-Beta.exe"
#define Version GetFileVersion(Stage + "\" + Binary)
[Setup]
AppId=com.victorfu.snaptray.longshot.beta
AppName=SnapTray Longshot Beta
AppVersion={#Version}
AppPublisher=SnapTray
DefaultDirName={localappdata}\Programs\SnapTray-Longshot-Beta
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
UninstallDisplayIcon={app}\{#Binary}
OutputDir={#Destination}
OutputBaseFilename=SnapTray-Longshot-Beta-{#Version}-x64
Compression=lzma2/fast
SolidCompression=yes
WizardStyle=modern
Uninstallable=not IsTestInstall
CreateUninstallRegKey=not IsTestInstall
UsePreviousAppDir=no
CloseApplications=no

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{userprograms}\SnapTray Longshot Beta"; Filename: "{app}\{#Binary}"; Check: not IsTestInstall

[Run]
Filename: "{app}\{#Binary}"; Description: "Start SnapTray Longshot Beta"; Flags: nowait postinstall skipifsilent

[Code]
function IsTestInstall: Boolean;
begin
  Result := ExpandConstant('{param:TESTINSTALL|0}') = '1';
end;
