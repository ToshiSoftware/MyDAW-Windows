; MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
; SPDX-License-Identifier: AGPL-3.0-only
;
; The installer (Inno Setup 6). Built by scripts/make-installer.ps1, which
; stages the files and passes:
;   /DAppVersion=4.0.0  /DDisplayVersion=4.0.0.YYYYMMDD.HHMM  /DStageDir=<folder with the files>
;   /DOutputDir=<folder>  /DSetupIcon=<icon.ico>
; Installs for all users (Program Files) or, when chosen in the first dialog,
; for the current user only. Registers .mydaw (MyDAW.Project, as
; scripts/register-file-association.ps1) and removes it again on uninstall.
; The user's settings (%APPDATA%\MyDAW) and projects are never touched.

#ifndef AppVersion
  #error AppVersion is not defined
#endif
; The version with the build time shown in MyDAW (e.g. 4.1.20261218.2110):
; the installer's name and the version Windows lists. The file's version
; information keeps AppVersion (each of its parts must be at most 65535).
#ifndef DisplayVersion
  #define DisplayVersion AppVersion
#endif

[Setup]
AppId={{6C0F7B52-3D1E-4B8A-9E5F-8A1D2C3B4E70}
AppName=MyDAW
AppVersion={#DisplayVersion}
AppVerName=MyDAW {#DisplayVersion}
AppPublisher=ToshiSoftware
AppPublisherURL=https://github.com/ToshiSoftware/MyDAW-Windows
AppSupportURL=https://github.com/ToshiSoftware/MyDAW-Windows
VersionInfoVersion={#AppVersion}
VersionInfoProductName=MyDAW
DefaultDirName={autopf}\MyDAW
DefaultGroupName=MyDAW
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ChangesAssociations=yes
SetupIconFile={#SetupIcon}
UninstallDisplayIcon={app}\MyDAW.exe
UninstallDisplayName=MyDAW
OutputDir={#OutputDir}
OutputBaseFilename=MyDAW-{#DisplayVersion}-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=auto
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"

[CustomMessages]
english.AssociateTask=Open .mydaw project files with MyDAW
japanese.AssociateTask=.mydaw プロジェクトファイルを MyDAW で開く
english.ProjectFileType=MyDAW Project
japanese.ProjectFileType=MyDAW プロジェクト

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "associate"; Description: "{cm:AssociateTask}"

[Files]
Source: "{#StageDir}\MyDAW.exe"; DestDir: "{app}"; Flags: ignoreversion
; The relay that lets AI clients (Claude Code) operate MyDAW (Settings > External Control (AI)).
Source: "{#StageDir}\mydaw-mcp.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\libmp3lame.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\LAME-COPYING.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#StageDir}\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion
; The operation manual, opened by Help → MyDAW Help (F1).
Source: "{#StageDir}\OperationManual_jp.pdf"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\OperationManual_en.pdf"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\MyDAW"; Filename: "{app}\MyDAW.exe"
Name: "{autodesktop}\MyDAW"; Filename: "{app}\MyDAW.exe"; Tasks: desktopicon

[Registry]
; HKA: HKLM for an all-users install, HKCU for a current-user one.
Root: HKA; Subkey: "Software\Classes\.mydaw"; ValueType: string; ValueName: ""; ValueData: "MyDAW.Project"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\MyDAW.Project"; ValueType: string; ValueName: ""; ValueData: "{cm:ProjectFileType}"; Flags: uninsdeletekey; Tasks: associate
Root: HKA; Subkey: "Software\Classes\MyDAW.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: """{app}\MyDAW.exe"",0"; Tasks: associate
Root: HKA; Subkey: "Software\Classes\MyDAW.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\MyDAW.exe"" ""%1"""; Tasks: associate
Root: HKA; Subkey: "Software\Classes\Applications\MyDAW.exe\SupportedTypes"; ValueType: string; ValueName: ".mydaw"; ValueData: ""; Flags: uninsdeletekey

[Run]
Filename: "{app}\MyDAW.exe"; Description: "{cm:LaunchProgram,MyDAW}"; Flags: nowait postinstall skipifsilent
