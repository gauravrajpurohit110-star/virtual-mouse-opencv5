[Setup]
AppName=Virtual Mouse (OpenCV 5)
AppVersion=1.1.0
AppPublisher=Gaurav
DefaultDirName={localappdata}\Programs\Virtual Mouse
DefaultGroupName=Virtual Mouse
PrivilegesRequired=lowest
OutputDir=..\installer_out
OutputBaseFilename=VirtualMouseSetup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional shortcuts:"

[Files]
Source: "..\dist\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\Virtual Mouse"; Filename: "{app}\virtual_mouse.exe"; WorkingDir: "{app}"
Name: "{group}\Virtual Mouse (Headless - Low CPU)"; Filename: "{app}\virtual_mouse.exe"; Parameters: "--no-preview"; WorkingDir: "{app}"
Name: "{group}\Uninstall Virtual Mouse"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Virtual Mouse"; Filename: "{app}\virtual_mouse.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\virtual_mouse.exe"; Description: "Launch Virtual Mouse"; Flags: nowait postinstall skipifsilent
