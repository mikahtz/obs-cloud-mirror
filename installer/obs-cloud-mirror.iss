#define MyAppName "OBS Cloud Mirror"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "OBS Cloud Mirror"
#define MyAppURL "https://github.com/mikahtz/obs-cloud-mirror"

[Setup]
AppId={{8F9E4C21-7A13-4E2B-9A41-2C6E90D4F110}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
DefaultDirName={commonappdata}\obs-studio\plugins\obs-cloud-mirror
DisableDirPage=yes
OutputBaseFilename=obs-cloud-mirror-setup-{#MyAppVersion}
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin

[Files]
Source: "..\build_x64\obs-cloud-mirror.dll"; DestDir: "{app}\bin\64bit"; Flags: ignoreversion
Source: "..\data\*"; DestDir: "{app}\data"; Flags: ignoreversion recursesubdirs createallsubdirs

[Messages]
FinishedLabel=OBS Cloud Mirror se ha instalado correctamente.%n%nReinicia OBS Studio y ve a Herramientas → Cloud Mirror - Configuración...
