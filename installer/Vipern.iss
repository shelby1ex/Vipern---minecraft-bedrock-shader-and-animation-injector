; Vipern installer (Inno Setup 6).
; Build with:  "C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\Vipern.iss

#define MyAppName "Vipern"
#define MyAppVersion "1.2.2"
#define MyAppPublisher "shelby1ex"
#define MyAppURL "https://github.com/shelby1ex/Vipern---minecraft-bedrock-shader-and-animation-injector"
#define MyAppExeName "Vipern.exe"

[Setup]
; A fresh AppId so the old 1.0.0 install (which pointed at the developer
; folder) is not silently uninstalled. The legacy registry entry is removed
; after installation by RemoveLegacyUninstallEntry below.
AppId={{B1E2F3A4-5C6D-7E8F-9A0B-1C2D3E4F5A6B}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}/releases
VersionInfoVersion=1.2.2.0
VersionInfoCompany={#MyAppPublisher}
VersionInfoDescription={#MyAppName} Launcher Setup
VersionInfoProductName={#MyAppName}
VersionInfoProductVersion={#MyAppVersion}

DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
UsePreviousAppDir=no
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

OutputDir=..\dist
OutputBaseFilename=VipernSetup
SetupIconFile=..\assets\vipern.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
CloseApplicationsFilter={#MyAppExeName}
RestartApplications=no
AllowNoIcons=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[InstallDelete]
; Refresh the bundled packs and assets on every upgrade.
Type: filesandordirs; Name: "{app}\assets"

[Files]
Source: "..\Vipern.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\vipern.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\assets\*"; DestDir: "{app}\assets"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
const
  LegacyAppId = '{A7B3C9D1-4E2F-5A6B-8C0D-1E2F3A4B5C6D}_is1';

function GetUninstallString(RootKey: Integer; const SubKey: String): String;
var
  Value: String;
begin
  Result := '';
  if RegQueryStringValue(RootKey, SubKey, 'UninstallString', Value) then
    Result := Value;
end;

procedure RemoveLegacyUninstallEntry();
var
  Key: String;
  OldDir: String;
begin
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + LegacyAppId;
  if RegQueryStringValue(HKCU, Key, 'InstallLocation', OldDir) then
  begin
    // Only drop the entry when it still points at the old developer folder.
    if CompareText(RemoveBackslashUnlessRoot(OldDir), RemoveBackslashUnlessRoot(ExpandConstant('{app}'))) <> 0 then
      RegDeleteKeyIncludingSubkeys(HKCU, Key);
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    RemoveLegacyUninstallEntry();
end;
