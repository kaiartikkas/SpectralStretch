; (task 25) Unsigned Inno Setup 6 installer for SpectralStretch (Windows x64).
; Built by packaging\windows\package.ps1, which passes StageDir/OutDir/AppVersion as /D
; defines. No code signing is performed.
;
;   VST3       -> {commonpf}\VST3\SpectralStretch.vst3
;   Standalone -> {autopf}\SpectralStretch\SpectralStretch.exe

#ifndef AppVersion
  #define AppVersion "7.0.0"
#endif
#ifndef StageDir
  #define StageDir "..\..\dist\stage"
#endif
#ifndef OutDir
  #define OutDir "..\..\dist"
#endif

[Setup]
AppId={{7B2E4C1A-5D3F-4A8B-9C6E-2F1D0A7B3C95}
AppName=SpectralStretch
AppVersion={#AppVersion}
AppPublisher=CustomAudio
DefaultDirName={autopf}\SpectralStretch
DefaultGroupName=SpectralStretch
DisableProgramGroupPage=yes
OutputDir={#OutDir}
OutputBaseFilename=SpectralStretch-{#AppVersion}-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallDisplayIcon={app}\SpectralStretch.exe
; Unsigned: Windows SmartScreen will warn about an unknown publisher.

[Files]
Source: "{#StageDir}\SpectralStretch.vst3\*"; DestDir: "{commonpf}\VST3\SpectralStretch.vst3"; \
    Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\SpectralStretch.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\SpectralStretch"; Filename: "{app}\SpectralStretch.exe"
Name: "{group}\Uninstall SpectralStretch"; Filename: "{uninstallexe}"
