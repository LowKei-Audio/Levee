; Levee Windows installer (Inno Setup 6).
; Built by CI: iscc /DAppVersion=1.0.0 /DBuildDir=..\build installer\Levee.iss
; Installs the VST3 and CLAP plug-ins to the standard shared folders (every DAW
; scans them) and, optionally, the standalone app with a Start menu shortcut.

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef BuildDir
  #define BuildDir "..\build"
#endif
#define Artefacts BuildDir + "\Levee_artefacts\Release"

[Setup]
AppId={{D2CA626E-822B-4741-86E6-64F642B94AC7}
AppName=LowKei Levee
AppVersion={#AppVersion}
AppVerName=LowKei Levee {#AppVersion}
AppPublisher=LowKei Audio
DefaultDirName={autopf}\LowKei\Levee
DefaultGroupName=LowKei Levee
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=Output
OutputBaseFilename=Levee-{#AppVersion}-Windows-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=LowKei Levee {#AppVersion}

[Types]
Name: "full"; Description: "VST3 and CLAP plug-ins and standalone app"
Name: "plugins"; Description: "Plug-ins only"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plug-in (Serato Studio, FL Studio, Ableton Live, Cubase, Studio One)"; Types: full plugins custom
Name: "clap"; Description: "CLAP plug-in (Bitwig Studio, Reaper, FL Studio)"; Types: full plugins custom
Name: "standalone"; Description: "Standalone app with the audition player (no DAW needed)"; Types: full

[Files]
Source: "{#Artefacts}\VST3\Levee.vst3\*"; DestDir: "{commoncf64}\VST3\Levee.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Artefacts}\CLAP\Levee.clap"; DestDir: "{commoncf64}\CLAP"; Components: clap; Flags: ignoreversion
Source: "{#Artefacts}\Standalone\Levee.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
Source: "..\docs\README.pdf"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\docs\README.txt"; DestDir: "{app}"; Flags: ignoreversion isreadme

[Icons]
Name: "{group}\Levee"; Filename: "{app}\Levee.exe"; Components: standalone
Name: "{group}\Levee README"; Filename: "{app}\README.pdf"
Name: "{group}\Uninstall Levee"; Filename: "{uninstallexe}"
