; SpasiX Studio installer (Inno Setup 6). Built by the GitHub release workflow:
;   ISCC /DAppVer=0.3.N /DSrcDir=..\dist /DOutName=SpasiX-Studio-v0.3.N-Setup SpasiX.iss
; Installs for the current user (no administrator password), so updates can run by themselves.

#ifndef AppVer
  #define AppVer "0.0.0"
#endif
#ifndef SrcDir
  #define SrcDir "..\dist"
#endif
#ifndef OutName
  #define OutName "SpasiX-Studio-Setup"
#endif

[Setup]
AppId={{6E2F3A51-7C1B-4D8E-9A4F-5B0C2D7E9F31}
AppName=SpasiX Studio
AppVersion={#AppVer}
AppVerName=SpasiX Studio v{#AppVer}
AppPublisher=SpasiX
DefaultDirName={localappdata}\Programs\SpasiX Studio
DefaultGroupName=SpasiX Studio
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir=..
OutputBaseFilename={#OutName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; the SpasiX logo on the setup file, in the wizard and in Apps & features
SetupIconFile=SpasiX.ico
WizardImageFile=wizard-side-0.bmp,wizard-side-1.bmp,wizard-side-2.bmp,wizard-side-3.bmp,wizard-side-4.bmp,wizard-side-5.bmp,wizard-side-6.bmp
WizardSmallImageFile=wizard-small-0.bmp,wizard-small-1.bmp,wizard-small-2.bmp,wizard-small-3.bmp,wizard-small-4.bmp,wizard-small-5.bmp,wizard-small-6.bmp
AppPublisherURL=https://github.com/GSkopje10/Spasix-Studio
VersionInfoCompany=SpasiX
VersionInfoDescription=SpasiX Studio Setup
VersionInfoProductName=SpasiX Studio
VersionInfoCopyright=SpasiX
UninstallDisplayIcon={app}\SpasiX Studio.exe
UninstallDisplayName=SpasiX Studio
CloseApplications=yes
RestartApplications=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
VersionInfoVersion={#AppVer}.0

[Tasks]
Name: "desktopicon"; Description: "Put a SpasiX Studio icon on the desktop"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#SrcDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\SpasiX Studio"; Filename: "{app}\SpasiX Studio.exe"
Name: "{group}\Uninstall SpasiX Studio"; Filename: "{uninstallexe}"
Name: "{autodesktop}\SpasiX Studio"; Filename: "{app}\SpasiX Studio.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\SpasiX Studio.exe"; Description: "Open SpasiX Studio now"; Flags: nowait postinstall skipifsilent

[Messages]
WelcomeLabel2=This installs SpasiX Studio v{#AppVer} on your computer.%n%nYour songs, recordings, presets and settings are kept in Documents\SpasiX Studio and are never touched by installing or updating.
