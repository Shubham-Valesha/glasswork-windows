; Glasswork's Windows installer: one file that, opened, installs the app for whoever opened it,
; and updates an installation already there. Built by windows/packaging/build_installer.ps1,
; which fills in the version and the build to pack.
;
; It installs for the person running it, under their own AppData, so it asks for no
; administrator and shows no UAC prompt. What the app keeps — tasks, notes, images — lives in
; the person's own data folder rather than here, so uninstalling leaves it alone.

#define AppName "Glasswork"
#define AppExe "glasswork.exe"
#define AppId "dev.mrhyperion.glasswork"
; Whose app this is, and where this build of it comes from.
#define AppOriginal "https://github.com/MrHyperIon101/glasswork"
#define AppPort "https://github.com/Shubham-Valesha/glasswork-windows"

; From the build script: the version out of pubspec.yaml, the build to pack, and where the
; installer goes. MSVCP140 and its two companions are the Visual C++ runtime the app and the
; notifications plugin link against, carried here so nothing else has to be installed first.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppVersionInfo
  #define AppVersionInfo "0.0.0.0"
#endif
#ifndef AppFileName
  #define AppFileName "Glasswork-Setup-0.0.0-x64"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\build\windows\installer\stage"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\build\windows\installer"
#endif

[Setup]
; What Windows knows this installation by. It must not change: an update is told from a
; second copy beside the old one by this alone.
AppId={{b21d9a44-3c07-4f6e-9a12-5d8e6c0b47f3}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
VersionInfoVersion={#AppVersionInfo}
VersionInfoCompany=Souvik Bagchi
VersionInfoDescription={#AppName} Setup
AppPublisher=Souvik Bagchi
AppPublisherURL={#AppOriginal}
AppSupportURL={#AppPort}
DefaultDirName={localappdata}\Programs\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
; For the person running it, not for everyone on the machine: no administrator, no UAC.
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename={#AppFileName}
SetupIconFile=..\..\windows\runner\resources\app_icon.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
LicenseFile=..\..\LICENSE
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; Closing Glasswork and replacing it is the uninstaller's and the installer's own business;
; anything else that gets in the way is reported rather than worked around.
CloseApplications=yes

[Tasks]
Name: "startmenuicon"; Description: "Put {#AppName} in the Start menu"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: startmenuicon
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
; The app registers itself with the Shell the first time it runs, so its reminders can arrive
; as toasts. Nothing of it is left behind once the app is gone.
Root: HKCU; Subkey: "Software\Classes\AppUserModelId\{#AppId}"; Flags: uninsdeletekey

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#StringChange(AppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Messages]
; Whoever opens this should know whose app it is before it lands on their machine.
WelcomeLabel2=This installs {#AppName} {#AppVersion} for you alone, so it needs no administrator.%n%n{#AppName} is Souvik Bagchi's task app, built for Linux and Android; this is the Windows build of it, and the app itself is his work: {#AppOriginal}%n%nClick Next to continue.
