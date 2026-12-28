#ifndef MyAppVersion
  #define MyAppVersion "1.3.10"
#endif

#ifndef SourceDistDir
  #define SourceDistDir "dist\WhitePin"
#endif

#ifndef OutputSetupDir
  #define OutputSetupDir "dist"
#endif

[Setup]
AppId={{5B9E4D2A-8C1F-4B63-A2D7-91F0E6C34812}
AppName=WhitePin
AppVersion={#MyAppVersion}
AppVerName=WhitePin {#MyAppVersion}
AppPublisher=WhitePin
AppPublisherURL=https://github.com/Baicaioo1/WhitePin
AppSupportURL=https://github.com/Baicaioo1/WhitePin/releases
DefaultDirName={autopf}\WhitePin
DefaultGroupName=WhitePin
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
AppMutex=Local\WhitePin_SingleInstance_Mutex
CloseApplications=yes
SetupIconFile=..\resources\app_icon.ico
UninstallDisplayIcon={app}\WhitePin.exe
UninstallDisplayName=WhitePin {#MyAppVersion}
OutputDir=..\{#OutputSetupDir}
OutputBaseFilename=WhitePin-v{#MyAppVersion}-win64-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create Desktop shortcut / 创建桌面快捷方式"; GroupDescription: "Additional tasks / 附加选项:"
Name: "autostart"; Description: "Start WhitePin automatically when signing in to Windows / 开机自动启动"; GroupDescription: "Additional tasks / 附加选项:"

[Files]
Source: "..\{#SourceDistDir}\*"; DestDir: "{app}"; Excludes: "whitepin.ini,snappin.ini"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\WhitePin"; Filename: "{app}\WhitePin.exe"
Name: "{group}\Uninstall WhitePin"; Filename: "{uninstallexe}"
Name: "{autodesktop}\WhitePin"; Filename: "{app}\WhitePin.exe"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "WhitePin"; ValueData: """{app}\WhitePin.exe"""; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\WhitePin.exe"; Description: "Launch WhitePin / 立即启动 WhitePin"; Flags: nowait postinstall skipifsilent
