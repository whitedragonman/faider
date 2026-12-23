; The Faider-next installer (Inno Setup 6). Built by tools\build-installer.ps1, which passes
; AppVersion (CMakeLists.txt's), Stage (the folder it laid the files out in) and Icon.
;
; What goes where:
;   the console, faider-scan and           Program Files\Faider-next (or, for one user,
;   faider-boost                            %LOCALAPPDATA%\Programs\Faider-next)
;   Faider.clap / Faider.vst3 / Faider.lv2   the formats' own folders: Common Files\CLAP, VST3 and
;                                           LV2 for everyone; for one user, %LOCALAPPDATA%\Programs\
;                                           Common\CLAP and VST3, and %APPDATA%\LV2
; Nothing else is needed: the C++ runtime is linked into every file.

#ifndef AppVersion
  #error Run tools\build-installer.ps1 (it passes the version and the folders)
#endif
#define AppName "Faider-next"
#define AppExe "Faider Console.exe"

[Setup]
; (AppId never changes: it's how an update finds the copy already installed. It isn't the old
; Faider's, so the two can be installed side by side.)
AppId={{6F1B2C9E-4A37-4E0B-9C53-2D8A7E51B0F4}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Faider
VersionInfoVersion={#AppVersion}
VersionInfoProductVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoCompany=Faider
VersionInfoDescription={#AppName} Setup
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
; For everyone (administrator; Program Files and Common Files) unless "for me only" is chosen, or
; /CURRENTUSER is given: then nothing asks for an administrator.
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
SetupIconFile={#Icon}
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName} {#AppVersion}
OutputDir={#Output}
OutputBaseFilename=Faider-next-{#AppVersion}-Setup
Compression=lzma2/max
SolidCompression=yes
CloseApplications=yes
LicenseFile={#Stage}\licences\Faider (AGPL-3.0).txt
SetupLogging=yes
; (an earlier version's Stream Deck plugin, removed from the installing user's own folder)
UsedUserAreasWarning=no

[Components]
Name: app; Description: "Faider Console"; Types: full compact custom; Flags: fixed
Name: clap; Description: "Faider as a CLAP plugin"; Types: full
Name: vst3; Description: "Faider as a VST3 plugin"; Types: full
Name: lv2; Description: "Faider as an LV2 plugin"; Types: full

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Stage}\app\*"; DestDir: "{app}"; Components: app; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Stage}\licences\*"; DestDir: "{app}\licences"; Components: app; Flags: ignoreversion
Source: "{#Stage}\CHANGELOG.md"; DestDir: "{app}"; Components: app; Flags: ignoreversion
; The plugins: for everyone, the formats' shared folders; for one user, theirs.
Source: "{#Stage}\plugins\Faider.clap"; DestDir: "{commoncf64}\CLAP"; Components: clap; Flags: ignoreversion; Check: IsAdminInstallMode
Source: "{#Stage}\plugins\Faider.clap"; DestDir: "{localappdata}\Programs\Common\CLAP"; Components: clap; Flags: ignoreversion; Check: not IsAdminInstallMode
Source: "{#Stage}\plugins\Faider.vst3\*"; DestDir: "{commoncf64}\VST3\Faider.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs; Check: IsAdminInstallMode
Source: "{#Stage}\plugins\Faider.vst3\*"; DestDir: "{localappdata}\Programs\Common\VST3\Faider.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs; Check: not IsAdminInstallMode
Source: "{#Stage}\plugins\Faider.lv2\*"; DestDir: "{commoncf64}\LV2\Faider.lv2"; Components: lv2; Flags: ignoreversion recursesubdirs createallsubdirs; Check: IsAdminInstallMode
Source: "{#Stage}\plugins\Faider.lv2\*"; DestDir: "{userappdata}\LV2\Faider.lv2"; Components: lv2; Flags: ignoreversion recursesubdirs createallsubdirs; Check: not IsAdminInstallMode

[InstallDelete]
; Left by earlier versions: the faider program and the Stream Deck plugin (remote control is gone for now).
Type: files; Name: "{app}\faider.exe"
; (SteamVR support is gone too)
Type: files; Name: "{app}\openvr_api.dll"
Type: files; Name: "{app}\licences\OpenVR (BSD-3-Clause).txt"
Type: filesandordirs; Name: "{userappdata}\Elgato\StreamDeck\Plugins\dev.faider.sdPlugin"

[Icons]
Name: "{autoprograms}\Faider Console"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\Faider Console"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,Faider Console}"; Flags: nowait postinstall skipifsilent runasoriginaluser
