#define MyAppName "OBS Cloud Mirror"
#define MyAppVersion "0.1.2"
#define MyAppPublisher "mikahtz · SSuite"
#define MyAppURL "https://mikahtz.github.io/obs-cloud-mirror/"

[Setup]
AppId={{8F9E4C21-7A13-4E2B-9A41-2C6E90D4F110}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL=https://github.com/mikahtz/obs-cloud-mirror/issues
DefaultDirName={commonappdata}\obs-studio\plugins\obs-cloud-mirror
DisableDirPage=yes
DisableProgramGroupPage=yes
OutputDir=..\dist
OutputBaseFilename=obs-cloud-mirror-setup-v{#MyAppVersion}
SetupIconFile=..\assets\obs-cloud-mirror.ico
UninstallDisplayIcon={app}\bin\64bit\obs-cloud-mirror.dll
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
CloseApplications=no
WizardStyle=modern

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "..\build_x64\obs-cloud-mirror.dll"; DestDir: "{app}\bin\64bit"; Flags: ignoreversion
Source: "..\data\*"; DestDir: "{app}\data"; Flags: ignoreversion recursesubdirs createallsubdirs

[Messages]
spanish.FinishedLabel=OBS Cloud Mirror v{#MyAppVersion} se ha instalado correctamente en OBS Studio.%n%nReinicia OBS Studio y ve a:%nHerramientas → Cloud Mirror - Configuración...
english.FinishedLabel=OBS Cloud Mirror v{#MyAppVersion} has been installed successfully into OBS Studio.%n%nRestart OBS Studio and open:%nTools → Cloud Mirror - Settings...
