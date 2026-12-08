#ifndef AppVersion
  #define AppVersion "1.0.2"
#endif
[Setup]
AppId={{4D649901-2759-42C2-9093-CFB3C0A4AA6B}
AppName=Openit
AppVersion={#AppVersion}
AppPublisher=k1nosraty
AppPublisherURL=https://github.com/k1nosraty/readme-viewer
DefaultDirName={localappdata}\Programs\README Viewer
DefaultGroupName=Openit
PrivilegesRequired=lowest
OutputDir=..\dist
OutputBaseFilename=Openit-{#AppVersion}-Windows-Setup
SetupIconFile=..\src-tauri\icons\icon.ico
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\openit.ico
[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"
[Files]
Source: "..\index.html"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\app.js"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\styles.css"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\Launch-README-Viewer.bat"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\CHANGELOG.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\src-tauri\icons\icon.ico"; DestDir: "{app}"; DestName: "openit.ico"; Flags: ignoreversion
Source: "..\docs\brand-concepts\openit-icon.svg"; DestDir: "{app}\docs\brand-concepts"; Flags: ignoreversion
Source: "..\docs\brand-concepts\openit-logo.svg"; DestDir: "{app}\docs\brand-concepts"; Flags: ignoreversion
Source: "..\src\*"; DestDir: "{app}\src"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\vendor\*"; DestDir: "{app}\vendor"; Flags: ignoreversion recursesubdirs createallsubdirs
[Icons]
Name: "{group}\Openit"; Filename: "{app}\index.html"; IconFilename: "{app}\openit.ico"
Name: "{autodesktop}\Openit"; Filename: "{app}\index.html"; IconFilename: "{app}\openit.ico"; Tasks: desktopicon
Name: "{group}\Uninstall Openit"; Filename: "{uninstallexe}"
[Run]
Filename: "{app}\index.html"; Description: "Open Openit"; Flags: shellexec nowait postinstall skipifsilent
