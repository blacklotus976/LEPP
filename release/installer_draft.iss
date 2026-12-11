; installer_draft.iss -- Inno Setup 6 script (DRAFT). Builds LEPP_Setup.exe from build\Release.
; Not runnable as is: the VST3 bundle does not exist yet (see RELEASE_CHECKLIST.md), and the app name / publisher are placeholders.
; Ships ONLY our own files: binaries, our preset JSONs, our fitted speaker/mic files. Never the NAM captures or IRs (data\amps, data\cabs, data\irs).

#define AppName "LEPP Amp Suite"
#define AppVersion "0.9.0"
#define Publisher "LEPP"
#define Rel "..\build\Release"

[Setup]
AppId={{6B0B5D7E-3F5A-4C1E-9B7A-LEPP00000001}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#Publisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
OutputBaseFilename=LEPP_Setup_{#AppVersion}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
Compression=lzma2
SolidCompression=yes
LicenseFile=EULA_placeholder.txt
; SignTool=signtool sign /fd sha256 /tr http://timestamp.digicert.com /td sha256 $f   (once there is a code-signing certificate)

[Files]
; the engine: the amp, its two CPU cores (AVX2 / x64, chosen at run time), the pedals, the UI
Source: "{#Rel}\lepp_amp.dll";            DestDir: "{app}"; Flags: ignoreversion
Source: "{#Rel}\lepp_ampcore_avx2.dll";   DestDir: "{app}"; Flags: ignoreversion
Source: "{#Rel}\lepp_ampcore_x64.dll";    DestDir: "{app}"; Flags: ignoreversion
Source: "{#Rel}\lepp_pedals.dll";         DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#Rel}\lepp_fxui.exe";           DestDir: "{app}"; Flags: ignoreversion
Source: "{#Rel}\glfw3.dll";               DestDir: "{app}"; Flags: ignoreversion
Source: "{#Rel}\fftw3f.dll";              DestDir: "{app}"; Flags: ignoreversion
; our fitted speakers and mics (numbers of our own model)
Source: "{#Rel}\speakers\*.txt";          DestDir: "{app}\speakers"; Flags: ignoreversion
Source: "{#Rel}\mics\*.txt";              DestDir: "{app}\mics"; Flags: ignoreversion
Source: "..\docs\manual\LEPP_Manual.html"; DestDir: "{app}\docs"; Flags: ignoreversion
; factory presets (amp, cab, rigs, SUPER) -> the user's preset folder, without overwriting the user's own changes
Source: "..\data\presets\*";              DestDir: "{userappdata}\LEPP\amp_presets"; Flags: recursesubdirs onlyifdoesntexist
; the VST3 bundle, once it is built:
; Source: "{#Rel}\LEPP.vst3\*";           DestDir: "{commoncf64}\VST3\LEPP.vst3"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\lepp_fxui.exe"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
