; HolicFX installer for OBS Studio 33 (Windows x64), built with Inno Setup 6.
; Built by package/build-package.ps1, which passes:
;   /DAppVersion=0.9.0 /DStageDir=<staged package folder> /DRepoDir=<repository> /DOutputDir=<output folder>
; Installs into the OBS 33 plugin layout: C:\ProgramData\obs-studio\plugins\holicfx\{bin\64bit,data}.
; Portable OBS is not supported by the installer; use the zip archive for it.

#ifndef AppVersion
  #error AppVersion is not defined
#endif

#define AppName "HolicFX"
#define AppPublisher "opeeh"
#define AppURL "https://github.com/opeeh/holicfx"

[Setup]
; Never reuse this AppId for another program; upgrades are matched by it.
AppId={{A01021EC-1D7B-4C89-91F3-CF76CED469C3}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
AppCopyright=Copyright (C) 2017-2023 Michael Fabian 'Xaymar' Dirks and contributors; HolicFX changes by opeeh
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup
VersionInfoCompany={#AppPublisher}

ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; ProgramData is writable without administrator rights, so the installer does not ask for them.
PrivilegesRequired=lowest
DefaultDirName={commonappdata}\obs-studio\plugins\holicfx
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
UsePreviousAppDir=no
DirExistsWarning=no
Uninstallable=yes
UninstallDisplayName={#AppName} (OBS Studio plugin)
CloseApplications=yes
RestartApplications=no

WizardStyle=modern
LicenseFile={#RepoDir}\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=holicfx-{#AppVersion}-windows-x64-obs33-setup
Compression=lzma2/ultra64
SolidCompression=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[InstallDelete]
; Remove the files of a previous version first, so no stale shaders or locale files stay behind.
Type: filesandordirs; Name: "{app}\bin"
Type: filesandordirs; Name: "{app}\data"

[Files]
Source: "{#StageDir}\plugins\holicfx\bin\64bit\*"; DestDir: "{app}\bin\64bit"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\plugins\holicfx\data\*"; DestDir: "{app}\data"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#RepoDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RepoDir}\NOTICE.md"; DestDir: "{app}"; Flags: ignoreversion

[UninstallDelete]
Type: dirifempty; Name: "{app}"

[Messages]
FinishedLabel=HolicFX is installed.%n%nStart OBS Studio, right-click a source, choose Filters and add an effect from Effect Filters.

[Code]
function IsObsRunning(): Boolean;
var
  ResultCode: Integer;
begin
  // find.exe returns 0 when obs64.exe is in the task list
  Result := Exec(ExpandConstant('{cmd}'), '/C tasklist /FI "IMAGENAME eq obs64.exe" /NH | find /I "obs64.exe" >NUL',
    '', SW_HIDE, ewWaitUntilTerminated, ResultCode) and (ResultCode = 0);
end;

function IsObsInstalled(): Boolean;
var
  Path: String;
begin
  Result := RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', Path)
    or RegQueryStringValue(HKCU, 'SOFTWARE\OBS Studio', '', Path)
    or FileExists(ExpandConstant('{commonpf64}\obs-studio\bin\64bit\obs64.exe'));
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
  if (not WizardSilent()) and (not IsObsInstalled()) then
    Result := MsgBox('OBS Studio was not found on this computer. HolicFX is a plugin for OBS Studio 33.' + #13#10 + #13#10 +
      'Install anyway?', mbConfirmation, MB_YESNO) = IDYES;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  while IsObsRunning() do begin
    if WizardSilent() then begin
      Result := 'OBS Studio is running. Close it and run the installer again.';
      exit;
    end;
    if MsgBox('OBS Studio is running. Close OBS, then click OK to continue.', mbInformation, MB_OKCANCEL) = IDCANCEL then begin
      Result := 'OBS Studio is still running. Close it and run the installer again.';
      exit;
    end;
  end;
end;

function InitializeUninstall(): Boolean;
begin
  Result := True;
  while IsObsRunning() do begin
    if UninstallSilent() then begin
      Result := False;
      exit;
    end;
    if MsgBox('OBS Studio is running. Close OBS, then click OK to continue.', mbInformation, MB_OKCANCEL) = IDCANCEL then begin
      Result := False;
      exit;
    end;
  end;
end;
