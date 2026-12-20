#ifndef Stage
  #error Stage must point to the staged F12020VR package folder
#endif
#ifndef PackageVersion
  #error PackageVersion must be supplied by tools/package.ps1
#endif
[Setup]
AppId={{98291AE4-4CB7-4574-8CB5-B79EA17E9E08}
AppName=F12020VR
AppVersion={#PackageVersion}
AppPublisher=Bohloney
DefaultDirName={code:DefaultGameDir}
AppendDefaultDirName=no
; Keep the target choice available when upgrading an existing install.
DisableDirPage=no
DisableProgramGroupPage=yes
DirExistsWarning=no
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
UninstallFilesDir={app}\F12020VR\uninstall
UninstallDisplayIcon={app}\F12020VR\F12020VR.exe
OutputDir={#Stage}\..
OutputBaseFilename=F12020VR-{#PackageVersion}-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=no
AppMutex=Global\F12020VR.Session
SetupLogging=yes
SetupIconFile=..\launcher\assets\F12020VR.ico

[Messages]
WizardSelectDir=Browse F1 2020 Installation
SelectDirDesc=Keep the detected folder or choose a different F1 2020 installation.
SelectDirBrowseLabel=Click Next to use this folder, or Browse to choose another installation.
BrowseDialogTitle=Browse F1 2020 Installation
BrowseDialogLabel=Select the F1 2020 folder containing F1_2020.exe.

[Files]
; The launcher and its payload stay together in a F12020VR subfolder. Game files
; are changed only by the launcher during a session and restored afterwards.
Source: "{#Stage}\F12020VR.exe"; DestDir: "{app}\F12020VR"; Flags: ignoreversion
Source: "{#Stage}\*"; DestDir: "{app}\F12020VR"; Excludes: "\F12020VR.exe"; Flags: ignoreversion recursesubdirs createallsubdirs

[InstallDelete]
; Test builds before 0.0.1's release shipped runtime-capabilities.json, which nothing reads.
Type: files; Name: "{app}\F12020VR\runtime-capabilities.json"

[Tasks]
Name: desktopicon; Description: "Create a desktop shortcut"; Flags: unchecked

[Icons]
Name: "{autoprograms}\F12020VR"; Filename: "{app}\F12020VR\F12020VR.exe"; WorkingDir: "{app}\F12020VR"
Name: "{autodesktop}\F12020VR"; Filename: "{app}\F12020VR\F12020VR.exe"; WorkingDir: "{app}\F12020VR"; Tasks: desktopicon

[Run]
Filename: "{app}\F12020VR\F12020VR.exe"; Description: "Open F12020VR"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Code]
var
  SuggestedGame: String;

function DefaultGameDir(Param: String): String;
begin
  if SuggestedGame <> '' then Result := SuggestedGame
  else Result := ExpandConstant('{commonpf32}\Steam\steamapps\common\F1 2020');
end;

procedure InitializeWizard();
var
  ResultCode, I: Integer;
  ExplicitDirectory: Boolean;
  Discovered: AnsiString;
begin
  ExplicitDirectory := False;
  for I := 1 to ParamCount do
    if CompareText(Copy(ParamStr(I), 1, 5), '/DIR=') = 0 then ExplicitDirectory := True;
  WizardForm.SelectDirLabel.Caption := 'Select the existing F1 2020 folder containing F1_2020.exe. No game files or saves are included.';
  ExtractTemporaryFile('F12020VR.exe');
  if Exec(ExpandConstant('{tmp}\F12020VR.exe'), '--discover "' + ExpandConstant('{tmp}\game-path.txt') + '"', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) and (ResultCode = 0) then
    if LoadStringFromFile(ExpandConstant('{tmp}\game-path.txt'), Discovered) then
    begin
      SuggestedGame := UTF8Decode(Discovered);
      if not ExplicitDirectory and (SuggestedGame <> '') and not FileExists(WizardDirValue() + '\F1_2020.exe') then
        WizardForm.DirEdit.Text := SuggestedGame;
    end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  ResultCode: Integer;
  ErrorText: AnsiString;
begin
  Result := '';
  if CheckForMutexes('Global\F12020VR.Session') then
  begin
    Result := 'Close F12020VR before installing.';
    exit;
  end;
  // Validates the executable, refuses while F1 2020 runs or file recovery is pending.
  if not Exec(ExpandConstant('{tmp}\F12020VR.exe'), '--check-install --game "' + WizardDirValue() + '" --error-log "' + ExpandConstant('{tmp}\install-error.txt') + '"', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) or (ResultCode <> 0) then
  begin
    Result := 'Game-folder validation failed. No package files were installed.';
    if LoadStringFromFile(ExpandConstant('{tmp}\install-error.txt'), ErrorText) then Result := Result + #13#10 + UTF8Decode(ErrorText);
  end;
end;

function InitializeUninstall(): Boolean;
var
  ResultCode: Integer;
  Launcher: String;
  ErrorText: AnsiString;
begin
  Result := False;
  if CheckForMutexes('Global\F12020VR.Session') then
  begin
    MsgBox('Close F1 2020 and F12020VR, letting F12020VR restore its files, before uninstalling.', mbError, MB_OK);
    exit;
  end;
  Launcher := ExpandConstant('{app}\F12020VR\F12020VR.exe');
  if FileExists(Launcher) and (not Exec(Launcher, '--check-uninstall --game "' + ExpandConstant('{app}') + '" --error-log "' + ExpandConstant('{tmp}\uninstall-error.txt') + '"', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) or (ResultCode <> 0)) then
  begin
    if LoadStringFromFile(ExpandConstant('{tmp}\uninstall-error.txt'), ErrorText) then
      MsgBox(UTF8Decode(ErrorText) + #13#10 + 'F12020VR was not uninstalled. Recovery data was preserved.', mbError, MB_OK)
    else
      MsgBox('F12020VR could not confirm that its files were restored. It was not uninstalled; recovery data was preserved.', mbError, MB_OK);
    exit;
  end;
  // Asked, never assumed (a silent uninstall keeps everything), as DiRT1VR's uninstaller: the session logs and
  // downloaded installers go to the Recycle Bin. Settings, profiles and driving controls always stay, for a reinstall.
  if FileExists(Launcher) and not UninstallSilent then
    if MsgBox('Also move F12020VR''s session logs and downloaded installers to the Recycle Bin?' + #13#10#13#10 +
              'Your F12020VR settings, profiles and driving controls are kept either way, and F1 2020''s own saves and settings are never touched.',
              mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
      Exec(Launcher, '--cleanup-uninstall --game "' + ExpandConstant('{app}') + '"', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Result := True;
end;
