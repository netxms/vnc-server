; NetXMS VNC Server installer.
;
; `make installer` in the repository root builds the binaries and this setup,
; signed with C:\signtool\signtool.cmd. By hand, after `make`:
;   ISCC.exe installer\nxvnc.iss
;
; Optional site files come from installer\bundle\ or /DBundleDir=<path>.
; See bundle\README.md for the supported files.
;
; To sign the binaries, the setup and the uninstaller, define Sign and a sign tool:
;   ISCC.exe /DSign "/Ssigntool=signtool.exe sign /fd sha256 /tr http://timestamp.digicert.com /td sha256 /a $f" installer\nxvnc.iss
;
; Silent install. Omit /setpasswd for no password on a clean install.
;   nxVNC-<version>-x64-setup.exe /VERYSILENT /SUPPRESSMSGBOXES /setpasswd=secret
; The password is 1-8 printable ASCII characters (the VNC limit), without " or
; a trailing \, and cannot begin with -.
; It is visible in the process list and in deployment logs while setup runs.
;
; The settings in ProgramData\NetXMS\VNC Server are kept on uninstall.

#ifndef BinDir
  #define BinDir "..\build\mingw64"
#endif
#ifndef BundleDir
  #define BundleDir "bundle"
#endif
#ifdef Sign
  #define SignFlag "signonce"
#else
  #define SignFlag ""
#endif

#define MyAppName "NetXMS VNC Server"
#define Major
#define Minor
#define Rev
#define Build
#define MyFileVersion GetVersionComponents(BinDir + "\nxVNC.exe", Major, Minor, Rev, Build)
#define MyAppVersion Str(Major) + "." + Str(Minor) + "." + Str(Rev)
#define ServiceName "nxvnc"
#define FirewallRule MyAppName
#define ConfigParent "{commonappdata}\NetXMS"
#define ConfigDir ConfigParent + "\VNC Server"
; Narrow these for the kiosk network, e.g. /DFirewallRemoteIP=10.0.0.0/8 /DFirewallProfile=domain,private
#ifndef FirewallRemoteIP
  #define FirewallRemoteIP "any"
#endif
#ifndef FirewallProfile
  #define FirewallProfile "any"
#endif

[Setup]
AppId=NetXMS-VNC-Server
AppMutex=Global\nxvnc_settings
AppName={#MyAppName}
AppVersion={#MyAppVersion}
VersionInfoVersion={#MyFileVersion}
AppPublisher=Raden Solutions
DefaultDirName={autopf}\NetXMS\VNC Server
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=6.2
OutputDir=setupfile
OutputBaseFilename=nxVNC-{#MyAppVersion}-x64-setup
Compression=lzma2/ultra
SolidCompression=yes
CloseApplications=no
UninstallDisplayIcon={app}\nxVNC.exe
#ifdef Sign
SignTool=signtool
#endif

[Files]
Source: "{#BundleDir}\nxvnc.ini"; DestDir: "{#ConfigDir}"; Flags: onlyifdoesntexist uninsneveruninstall skipifsourcedoesntexist
Source: "{#BundleDir}\logo.png"; DestDir: "{#ConfigDir}"; Flags: onlyifdoesntexist uninsneveruninstall skipifsourcedoesntexist
Source: "{#BundleDir}\blank.txt"; DestDir: "{#ConfigDir}"; Flags: onlyifdoesntexist uninsneveruninstall skipifsourcedoesntexist
Source: "{#BinDir}\nxVNC-settings.exe"; DestDir: "{app}"; Flags: ignoreversion {#SignFlag}
Source: "{#BinDir}\nxVNC.exe"; DestDir: "{app}"; Flags: ignoreversion {#SignFlag}; AfterInstall: SetRequestedPassword

[Icons]
Name: "{autoprograms}\NetXMS VNC Server Settings"; Filename: "{app}\nxVNC-settings.exe"

[Run]
Filename: "{app}\nxVNC.exe"; Parameters: "-softwarecad"; Flags: runhidden; StatusMsg: "Enabling software Ctrl+Alt+Del..."
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""{#FirewallRule}"""; Flags: runhidden
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""{#FirewallRule}"" dir=in action=allow program=""{app}\nxVNC.exe"" protocol=TCP profile={#FirewallProfile} remoteip={#FirewallRemoteIP} enable=yes"; Flags: runhidden; StatusMsg: "Adding firewall rule..."
Filename: "{sys}\sc.exe"; Parameters: "config {#ServiceName} start= auto"; Flags: runhidden; Check: PasswordNotRequested
Filename: "{app}\nxVNC.exe"; Parameters: "-install"; Flags: runhidden; StatusMsg: "Installing and starting service..."; Check: CanInstallService

[UninstallRun]
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""{#FirewallRule}"""; Flags: runhidden; RunOnceId: "DeleteFirewallRule"

[Code]
function RunHidden(const FileName, Params: String): Boolean;
var
  ResultCode: Integer;
begin
  Result := Exec(FileName, Params, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) and (ResultCode = 0);
  if not Result then
    Log('Command failed (' + IntToStr(ResultCode) + '): ' + FileName + ' ' + Params);
end;

// The shared NetXMS parent can inherit create permissions from ProgramData.
// The VNC Server folder and its INIs allow writes only by trusted accounts.
function ConfigDirAction(const Dir, Action: String): Boolean;
var
  ScriptFile, Script: String;
begin
  ScriptFile := ExpandConstant('{tmp}\nxvnc_config_acl.ps1');
  Script :=
    'param([string]$Dir, [string]$Action)' + #13#10 +
    '$ErrorActionPreference = "Stop"' + #13#10 +
    '$sidType = [System.Security.Principal.SecurityIdentifier]' + #13#10 +
    '$trusted = @("S-1-5-18", "S-1-5-32-544", "S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464", [System.Security.Principal.WindowsIdentity]::GetCurrent().User.Value)' + #13#10 +
    '# DeleteChild, Delete, WriteDAC, WriteOwner, GenericAll, GenericWrite' + #13#10 +
    '$parentMask = 0x500D0040' + #13#10 +
    '# Also WriteData, AppendData and WriteEA for the folder and INIs' + #13#10 +
    '$writeMask = 0x500D0056' + #13#10 +
    '$protectedDacl = "D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FRFX;;;BU)"' + #13#10 +
    'function Test-TrustedPath([string]$Path, [int64]$Mask, [bool]$Directory) {' + #13#10 +
    '  $item = Get-Item -LiteralPath $Path -Force' + #13#10 +
    '  if ($item.PSIsContainer -ne $Directory) { return $false }' + #13#10 +
    '  if ($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) { return $false }' + #13#10 +
    '  $acl = Get-Acl -LiteralPath $Path' + #13#10 +
    '  if ($trusted -notcontains $acl.GetOwner($sidType).Value) { return $false }' + #13#10 +
    '  foreach ($ace in $acl.GetAccessRules($true, $true, $sidType)) {' + #13#10 +
    '    if ($ace.AccessControlType -ne [System.Security.AccessControl.AccessControlType]::Allow) { continue }' + #13#10 +
    '    if ($ace.PropagationFlags -band [System.Security.AccessControl.PropagationFlags]::InheritOnly) { continue }' + #13#10 +
    '    if ($trusted -contains $ace.IdentityReference.Value) { continue }' + #13#10 +
    '    if ([int64]$ace.FileSystemRights -band $Mask) { return $false }' + #13#10 +
    '  }' + #13#10 +
    '  return $true' + #13#10 +
    '}' + #13#10 +
    'function Test-TrustedLeaf {' + #13#10 +
    '  if (-not (Test-TrustedPath $Dir $writeMask $true)) { return $false }' + #13#10 +
    '  foreach ($ini in Get-ChildItem -LiteralPath $Dir -Filter *.ini -Force) {' + #13#10 +
    '    if (-not (Test-TrustedPath $ini.FullName $writeMask $false)) { return $false }' + #13#10 +
    '  }' + #13#10 +
    '  return $true' + #13#10 +
    '}' + #13#10 +
    'try {' + #13#10 +
    '  if ($Action -eq "parent") {' + #13#10 +
    '    if (Test-TrustedPath $Dir $parentMask $true) { exit 0 }' + #13#10 +
    '    exit 1' + #13#10 +
    '  }' + #13#10 +
    '  if ($Action -eq "protect") {' + #13#10 +
    '    $acl = New-Object System.Security.AccessControl.DirectorySecurity' + #13#10 +
    '    $acl.SetSecurityDescriptorSddlForm($protectedDacl)' + #13#10 +
    '    [void][System.IO.Directory]::CreateDirectory($Dir, $acl)' + #13#10 +
    '  }' + #13#10 +
    '  if (-not (Test-TrustedLeaf)) { exit 1 }' + #13#10 +
    '  if ($Action -eq "protect") {' + #13#10 +
    '    $acl = Get-Acl -LiteralPath $Dir' + #13#10 +
    '    $acl.SetSecurityDescriptorSddlForm($protectedDacl, [System.Security.AccessControl.AccessControlSections]::Access)' + #13#10 +
    '    Set-Acl -LiteralPath $Dir -AclObject $acl' + #13#10 +
    '    # Reset descendants against the protected DACL, keeping the leaf protected throughout.' + #13#10 +
    '    $icacls = "$env:SystemRoot\System32\icacls.exe"' + #13#10 +
    '    if (Get-ChildItem -LiteralPath $Dir -Force | Select-Object -First 1) {' + #13#10 +
    '      & $icacls (Join-Path $Dir "*") /reset /T /C /L /Q' + #13#10 +
    '      if ($LASTEXITCODE -ne 0) { exit 1 }' + #13#10 +
    '    }' + #13#10 +
    '    & $icacls $Dir /setowner "*S-1-5-32-544" /T /C /L /Q' + #13#10 +
    '    if ($LASTEXITCODE -ne 0) { exit 1 }' + #13#10 +
    '  }' + #13#10 +
    '  exit 0' + #13#10 +
    '} catch { exit 1 }' + #13#10;
  Result := SaveStringToFile(ScriptFile, Script, False) and
    RunHidden(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File ' + AddQuotes(ScriptFile) +
      ' -Dir ' + AddQuotes(Dir) + ' -Action ' + Action);
end;

// Verify the parent before accessing the product folder. Move an untrusted
// product folder aside, then ensure the protected ACL on the active folder.
function SecureSharedConfigDir: String;
var
  Parent, Dir, Quarantine: String;
begin
  Result := '';
  Parent := ExpandConstant('{#ConfigParent}');
  if not DirExists(Parent) and not CreateDir(Parent) and not DirExists(Parent) then
  begin
    Result := 'Failed to create ' + Parent;
    Log(Result);
    Exit;
  end;
  if not ConfigDirAction(Parent, 'parent') then
  begin
    Result := 'The permissions or owner of ' + Parent + ' could not be verified. Setup requires a trusted NetXMS folder.';
    Log(Result);
    Exit;
  end;

  Dir := ExpandConstant('{#ConfigDir}');
  if (DirExists(Dir) or FileExists(Dir)) and not ConfigDirAction(Dir, 'leaf') then
  begin
    Quarantine := Dir + '.untrusted-' + GetDateTimeString('yyyymmddhhnnss', #0, #0);
    if not RenameFile(Dir, Quarantine) then
    begin
      Result := Dir + ' was created or can be modified by a non-administrator account and could not be moved aside. Remove it and run Setup again.';
      Log(Result);
      Exit;
    end;
    Log('Untrusted ProgramData configuration moved to ' + Quarantine);
  end;

  if not ConfigDirAction(Dir, 'protect') then
  begin
    Result := 'Failed to secure the permissions of ' + Dir;
    Log(Result);
  end;
end;

const
  ServerOK = 0;
  ServiceDoesNotExist = 1060;
  PasswordSetupError = 10;
  MissingRuntime = 'The Universal C Runtime is missing. On Windows 8 or 8.1, install update KB2999226 and run Setup again.';

var
  RequestedPassword: String;
  DisabledExistingService, PasswordSetupSucceeded: Boolean;

// Stop the service and the nxVNC.exe processes from this install. Remove mode
// also deletes the service and waits for it to disappear.
function ControlServer(const Mode: String): Integer;
var
  ScriptFile, Script, Params: String;
begin
  ScriptFile := ExpandConstant('{tmp}\nxvnc_stop.ps1');
  Script :=
    'param([string]$Exe, [string]$Mode)' + #13#10 +
    '$ErrorActionPreference = "Stop"' + #13#10 +
    '$filter = "Name=''{#ServiceName}''"' + #13#10 +
    'try {' + #13#10 +
    '  $svc = Get-CimInstance Win32_Service -Filter $filter' + #13#10 +
    '  if ($svc) {' + #13#10 +
    '    if ($svc.State -ne "Stopped") {' + #13#10 +
    '      Stop-Service -Name "{#ServiceName}" -Force' + #13#10 +
    '      (Get-Service -Name "{#ServiceName}").WaitForStatus("Stopped", [TimeSpan]::FromSeconds(30))' + #13#10 +
    '    }' + #13#10 +
    '    if ($Mode -eq "remove") { & "$env:SystemRoot\System32\sc.exe" delete "{#ServiceName}" | Out-Null }' + #13#10 +
    '  }' + #13#10 +
    '  for ($i = 0; $i -lt 150; $i++) {' + #13#10 +
    '    $procs = @(Get-CimInstance Win32_Process -Filter "Name=''nxVNC.exe''" | Where-Object { $_.ExecutablePath -eq $Exe })' + #13#10 +
    '    $svcLeft = ($Mode -eq "remove") -and (Get-CimInstance Win32_Service -Filter $filter)' + #13#10 +
    '    if ($procs.Count -eq 0 -and -not $svcLeft) { exit 0 }' + #13#10 +
    '    $procs | Invoke-CimMethod -MethodName Terminate | Out-Null' + #13#10 +
    '    Start-Sleep -Milliseconds 200' + #13#10 +
    '  }' + #13#10 +
    '  exit 1' + #13#10 +
    '} catch { exit 1 }' + #13#10;
  Params := '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File ' + AddQuotes(ScriptFile) +
    ' -Exe ' + AddQuotes(ExpandConstant('{app}\nxVNC.exe')) + ' -Mode ' + Mode;
  if not SaveStringToFile(ScriptFile, Script, False) or
     not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'), Params, '', SW_HIDE, ewWaitUntilTerminated, Result) then
    Result := 1;
  Log('ControlServer(' + Mode + ') exit code ' + IntToStr(Result));
end;

function IsValidPassword(const P: String): Boolean;
var
  I: Integer;
begin
  if P = '' then
  begin
    Result := True;
    Exit;
  end;
  Result := (Length(P) <= 8) and (P[1] <> '-') and (P[Length(P)] <> '\');
  for I := 1 to Length(P) do
    if (Ord(P[I]) < 32) or (Ord(P[I]) > 126) or (P[I] = '"') then
      Result := False;
end;

function InitializeSetup: Boolean;
begin
  Result := FileExists(ExpandConstant('{sys}\ucrtbase.dll'));
  if not Result then
  begin
    Log(MissingRuntime);
    SuppressibleMsgBox(MissingRuntime, mbError, MB_OK, IDOK);
    Exit;
  end;

  RequestedPassword := ExpandConstant('{param:setpasswd|}');
  Result := IsValidPassword(RequestedPassword);
  if not Result then
    SuppressibleMsgBox('Leave /setpasswd empty for no password on a clean install, or enter 1-8 printable ASCII characters. A password cannot contain ", end with \, or begin with -.', mbError, MB_OK, IDOK);
end;

function SetServiceStartup(const Mode: String; var Code: Integer): Boolean;
begin
  Result := Exec(ExpandConstant('{sys}\sc.exe'), 'config {#ServiceName} start= ' + Mode,
    '', SW_HIDE, ewWaitUntilTerminated, Code);
  Log('Setting {#ServiceName} startup to ' + Mode + ' returned ' + IntToStr(Code));
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
begin
  Result := SecureSharedConfigDir;
  if Result <> '' then
    Exit;
  // Stop first: a failed stop aborts setup and must leave the start type as it was.
  if ControlServer('stop') <> ServerOK then
  begin
    Result := 'Could not stop the running {#MyAppName}.';
    Exit;
  end;
  if RequestedPassword <> '' then
  begin
    // On upgrade, the automatic service already points at the exe we replace.
    if not SetServiceStartup('disabled', Code) or ((Code <> ServerOK) and (Code <> ServiceDoesNotExist)) then
    begin
      Result := 'Could not disable the existing {#ServiceName} service.';
      Exit;
    end;
    DisabledExistingService := Code = ServerOK;
  end;
end;

procedure SetRequestedPassword;
var
  Code: Integer;
  Failure: String;
begin
  if RequestedPassword = '' then
    Exit;

  // The bundled INI is already in place. Log errors without the command line.
  Failure := '';
  if not Exec(ExpandConstant('{app}\nxVNC.exe'), '-setpasswd ' + AddQuotes(RequestedPassword),
    '', SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> ServerOK) then
    Failure := 'Could not write the requested password.'
  else if DisabledExistingService then
  begin
    if not SetServiceStartup('auto', Code) or (Code <> ServerOK) then
      Failure := 'Could not restore automatic startup for the {#ServiceName} service.';
  end;

  PasswordSetupSucceeded := Failure = '';
  if not PasswordSetupSucceeded then
  begin
    Log(Failure + ' Error code ' + IntToStr(Code) + '.');
    SuppressibleMsgBox(Failure + ' Setup will skip service installation and startup.', mbError, MB_OK, IDOK);
  end;
end;

function PasswordNotRequested: Boolean;
begin
  Result := RequestedPassword = '';
end;

function CanInstallService: Boolean;
begin
  Result := PasswordNotRequested or PasswordSetupSucceeded;
end;

function GetCustomSetupExitCode: Integer;
begin
  Result := 0;
  if not CanInstallService then
    Result := PasswordSetupError;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Code: Integer;
begin
  if CurUninstallStep <> usUninstall then
    Exit;
  Code := ControlServer('remove');
  if Code <> ServerOK then
  begin
    SuppressibleMsgBox('Could not stop and remove the {#ServiceName} service. Nothing was uninstalled.', mbError, MB_OK, IDOK);
    Abort;
  end;
end;
