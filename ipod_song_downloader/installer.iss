#define MyAppName "iPod Song Downloader"
#define MyAppVersion "1.0.0"
#define MyAppExeName "iPod Song Downloader.exe"

[Setup]
AppId={{8D4F2B7A-6C13-4E9A-9B42-5F1E3C7A8D20}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher=iPod Song Downloader
UninstallDisplayName={#MyAppName}
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppName}
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=commandline
DisableProgramGroupPage=yes
OutputDir=dist_installer
OutputBaseFilename=iPodSongDownloader_Setup
SetupIconFile=resources\icon.ico
UninstallDisplayIcon={app}\resources\icon.ico
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a Desktop shortcut"; GroupDescription: "Additional shortcuts:"

[Files]
Source: "dist_build\iPod Song Downloader\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; Keep a top-level copy so Desktop/Start Menu shortcuts and UninstallDisplayIcon always find the logo.
Source: "resources\icon.ico"; DestDir: "{app}\resources"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\resources\icon.ico"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\resources\icon.ico"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Launch {#MyAppName}"; Flags: nowait postinstall skipifsilent
