; Quicksilver Windows installer (Inno Setup 6). PLAN.md F7, REQUIREMENTS INS-1..4, ADR-003.
; Build with installer\build_installer.bat, which stages the files and passes
; the paths below with /D. Compiling by hand:
;   ISCC.exe /DStageDir=<stage> installer\quicksilver.iss
;
; Wizard pages, in order: Welcome -> License (MIT) -> "Not affiliated with
; Grinding Gear Games" notice -> Install folder -> Start Menu folder ->
; Shortcuts (optional desktop icon) -> Ready -> Install -> Finish with a
; "Launch Quicksilver" checkbox.

#ifndef AppVersion
  ; The product version lives in the repo-root VERSION file (CLAUDE.md "Versioning").
  #define VersionFile FileOpen(AddBackslash(SourcePath) + "..\VERSION")
  #define AppVersion Trim(FileRead(VersionFile))
  #expr FileClose(VersionFile)
#endif
#ifndef StageDir
  #define StageDir "..\dist\stage"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

#define AppName "Quicksilver"
#define AppExe "Quicksilver.exe"

[Setup]
; Never change AppId: it ties upgrades and the uninstaller to this app.
AppId={{7F3DA124-26D9-4D43-BC22-C2173EACCBB0}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=dxu13UW
AppPublisherURL=https://github.com/dxu13UW/Quicksilver
AppSupportURL=https://github.com/dxu13UW/Quicksilver/issues
AppUpdatesURL=https://github.com/dxu13UW/Quicksilver/releases
AppComments=Path of Exile companion app. Not affiliated with Grinding Gear Games.
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableWelcomePage=no
DisableDirPage=no
DisableProgramGroupPage=no
AllowNoIcons=yes
LicenseFile=..\LICENSE
InfoBeforeFile=notice.txt
OutputDir={#OutputDir}
OutputBaseFilename=Quicksilver-Setup
SetupIconFile=..\frontend\resources\icons\quicksilver.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
; Restart Manager: offer to close a running Quicksilver (and its backend)
; before files are replaced or removed.
CloseApplications=yes
RestartApplications=no
; The uninstaller's "remove my settings too" question deletes per-user folders.
UsedUserAreasWarning=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; The Qt client, deployed by frontend\build_release.bat (windeployqt).
Source: "{#StageDir}\app\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; The self-contained Elixir release (ERTS included), from `mix release` (B6).
Source: "{#StageDir}\backend\*"; DestDir: "{app}\backend"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "notice.txt"; DestDir: "{app}"; DestName: "NOTICE.txt"; Flags: ignoreversion
; Microsoft Visual C++ 2015-2022 x64 runtime, needed by Quicksilver.exe and
; erl.exe. Installed only when missing or older than the build tools.
Source: "{#StageDir}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall; Check: VCRedistNeeded

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing the Microsoft Visual C++ runtime..."; Flags: waituntilterminated; Check: VCRedistNeeded
Filename: "{app}\{#AppExe}"; Description: "Launch {#AppName}"; Flags: nowait postinstall skipifsilent
; In-app update (PROTOCOL "Updates"): the app runs this installer with /SILENT and quits,
; so start it again when done, as the signed-in user, not elevated.
Filename: "{app}\{#AppExe}"; Flags: nowait runasoriginaluser; Check: WizardSilent

[UninstallDelete]
; Files the backend may create next to itself at run time.
Type: files; Name: "{app}\backend\erl_crash.dump"
Type: dirifempty; Name: "{app}\backend"
Type: dirifempty; Name: "{app}"

[Code]
const
  // Minimum runtime minor version: the MSVC 14.44 build tools used for the build.
  VCMinMinor = 44;

function VCRedistNeeded: Boolean;
var
  Installed, Major, Minor: Cardinal;
  Key: String;
begin
  Key := 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64';
  Result := True;
  if RegQueryDWordValue(HKLM64, Key, 'Installed', Installed) and (Installed = 1) and
     RegQueryDWordValue(HKLM64, Key, 'Major', Major) and
     RegQueryDWordValue(HKLM64, Key, 'Minor', Minor) then
    Result := (Major < 14) or ((Major = 14) and (Minor < VCMinMinor));
end;

// SECURITY_REVIEW #4: a folder outside Program Files (e.g. C:\Quicksilver)
// inherits "Authenticated Users: modify" from the drive root, so another
// Windows user could replace the exe or the backend files. Replace the
// inherited ACL with: Administrators + SYSTEM full control, Users read and
// run. Inheritable, so it applies to everything installed under {app}.
procedure LockDownAppDir();
var
  ResultCode: Integer;
  Params: String;
begin
  Params := '"' + ExpandConstant('{app}') + '" /inheritance:r ' +
            '/grant:r *S-1-5-32-544:(OI)(CI)F *S-1-5-18:(OI)(CI)F *S-1-5-32-545:(OI)(CI)RX /Q';
  if not Exec(ExpandConstant('{sys}\icacls.exe'), Params, '', SW_HIDE, ewWaitUntilTerminated, ResultCode)
     or (ResultCode <> 0) then
    Log(Format('icacls on {app} failed (code %d); folder keeps its inherited permissions', [ResultCode]));
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    LockDownAppDir();
end;

// INS-3: the program is always removed; the user's settings, saved map
// sessions and logs stay unless the user chooses to remove them too.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usPostUninstall) and (not UninstallSilent) then
  begin
    if MsgBox('Also remove your Quicksilver settings, saved map sessions and logs?' + #13#10 + #13#10 +
              'Choose No to keep them for a later reinstall.',
              mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
    begin
      DelTree(ExpandConstant('{userappdata}\Quicksilver'), True, True, True);
      DelTree(ExpandConstant('{localappdata}\Quicksilver'), True, True, True);
    end;
  end;
end;
