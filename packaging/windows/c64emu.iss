; Inno Setup script for the Windows installer, C64Emu-<version>-windows-x64-setup.exe.
; Build it with tools\build-installer.ps1 after tools\build-windows.ps1. It is written to
; build\installer; tools\collect-release.ps1 copies it to dist\release with the other downloads.
;
; Installs for the current user (no administrator rights) into %LOCALAPPDATA%\Programs\C64Emu.
; A running C64Emu is closed first. The C64 ROM files are not part of the installer: the
; program asks for their folder (File > Set ROM Folder). Settings and the log go to
; %APPDATA%\C64Emu, because an installed copy has no c64Emu.ini beside the exe.
;
; The AppId below identifies this program to Windows for upgrades and uninstall.
; Never change it.

#define Root AddBackslash(SourcePath) + "..\.."
#define AppExe Root + "\dist\c64emu.exe"
#if !FileExists(AppExe)
  #error dist\c64emu.exe is missing: run tools\build-windows.ps1 first
#endif
#define AppVersion GetStringFileInfo(AppExe, "ProductVersion")

[Setup]
AppId={{40B71758-F28D-4DF6-922B-66F4E1F6CB34}
AppName=C64Emu
AppVersion={#AppVersion}
AppVerName=C64Emu {#AppVersion}
AppPublisher=Tim Cottrill
AppCopyright=Copyright (C) 2026 Tim Cottrill
AppComments=A Commodore 64 emulator for Windows and Linux.
DefaultDirName={autopf}\C64Emu
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
SetupIconFile={#Root}\packaging\icons\c64emu.ico
UninstallDisplayIcon={app}\c64emu.exe
UninstallDisplayName=C64Emu
VersionInfoVersion={#AppVersion}
OutputDir={#Root}\build\installer
OutputBaseFilename=C64Emu-{#AppVersion}-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=force
RestartApplications=no

[Tasks]
Name: desktopicon; Description: "Create a &desktop shortcut"; Flags: unchecked

[Files]
Source: "{#AppExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Root}\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Root}\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#Root}\resid16\COPYING"; DestDir: "{app}"; DestName: "reSID-licence.txt"; Flags: ignoreversion
Source: "{#Root}\vendor\wxWidgets\docs\licence.txt"; DestDir: "{app}"; DestName: "wxWidgets-licence.txt"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\C64Emu"; Filename: "{app}\c64emu.exe"
Name: "{autodesktop}\C64Emu"; Filename: "{app}\c64emu.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\c64emu.exe"; Description: "Start C64Emu"; Flags: nowait postinstall skipifsilent

[Code]
// Inno Setup 6.7 leaves too little room left of the task check boxes above 100% DPI,
// so their left edge is cut off; this margin shows them whole.
procedure InitializeWizard;
begin
  WizardForm.TasksList.Offset := ScaleX(4);
end;
