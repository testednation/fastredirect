; FastRedirect Unified Installer (Inno Setup 7 / 6)
; Installs x64 + x86 runtime/proxy/injector support on 64-bit Windows, or native x86 on 32-bit Windows.

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif

[Setup]
AppId={{D6E94B2A-7C41-4F92-A84E-8F11E3A5C901}
AppName=FastRedirect
AppVersion={#AppVersion}
AppVerName=FastRedirect {#AppVersion}
AppPublisher=ibay770
AppPublisherURL=https://gitlab.com/ibay770/fastredirect
AppSupportURL=https://gitlab.com/ibay770/fastredirect/-/issues
AppUpdatesURL=https://gitlab.com/ibay770/fastredirect/-/releases
DefaultDirName={autopf}\FastRedirect
DefaultGroupName=FastRedirect
AllowNoIcons=yes
LicenseFile=..\LICENSE
SetupIconFile=..\assets\fastredirect.ico
UninstallDisplayIcon={app}\fastredirect_ui.exe
UninstallDisplayName=FastRedirect {#AppVersion}
OutputDir=..\release
OutputBaseFilename=FastRedirect-Setup-v{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible or x86compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ChangesEnvironment=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Types]
Name: "full"; Description: "Full installation (Studio GUI, CLI, x64+x86 runtimes, proxies & samples)"
Name: "compact"; Description: "Compact installation (Studio GUI, CLI, runtimes & proxies)"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "core"; Description: "FastRedirect Studio GUI, CLI, Runtimes & Proxy DLLs"; Types: full compact custom; Flags: fixed
Name: "samples"; Description: "Synthetic legacy test applications (GDI, Hardcoded-White, Console)"; Types: full

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "addtopath"; Description: "Add FastRedirect CLI to user PATH"; GroupDescription: "System Integration:"
Name: "explorerctx"; Description: "Add 'Launch with FastRedirect' to .exe right-click menu"; GroupDescription: "System Integration:"

[Files]
; === 64-bit Windows: install native x64 CLI/GUI + BOTH x64 & x86 runtimes/injectors/proxies ===
Source: "..\dist\fastredirect.exe"; DestDir: "{app}"; DestName: "fastredirect.exe"; Components: core; Check: Is64BitInstallMode; Flags: ignoreversion
Source: "..\dist\fastredirect_ui.exe"; DestDir: "{app}"; DestName: "fastredirect_ui.exe"; Components: core; Check: Is64BitInstallMode; Flags: ignoreversion
Source: "..\dist\fr_runtime64.dll"; DestDir: "{app}"; Components: core; Check: Is64BitInstallMode; Flags: ignoreversion
Source: "..\dist\fr_inject64.exe"; DestDir: "{app}"; Components: core; Check: Is64BitInstallMode; Flags: ignoreversion
Source: "..\dist\proxy\x64\version.dll"; DestDir: "{app}\proxy\x64"; Components: core; Check: Is64BitInstallMode; Flags: ignoreversion

; === 32-bit Windows: install native x86 CLI/GUI as primary names ===
Source: "..\dist\fastredirect32.exe"; DestDir: "{app}"; DestName: "fastredirect.exe"; Components: core; Check: not Is64BitInstallMode; Flags: ignoreversion
Source: "..\dist\fastredirect_ui32.exe"; DestDir: "{app}"; DestName: "fastredirect_ui.exe"; Components: core; Check: not Is64BitInstallMode; Flags: ignoreversion

; === Always install 32-bit runtime, injector & proxy (needed on both 32-bit and 64-bit Windows for WoW64 legacy apps) ===
Source: "..\dist\fr_runtime32.dll"; DestDir: "{app}"; Components: core; Flags: ignoreversion
Source: "..\dist\fr_inject32.exe"; DestDir: "{app}"; Components: core; Flags: ignoreversion
Source: "..\dist\proxy\x86\version.dll"; DestDir: "{app}\proxy\x86"; Components: core; Flags: ignoreversion

; === Default config (preserve user edits on upgrade) & docs ===
Source: "..\dist\fastredirect.json"; DestDir: "{app}"; Components: core; Flags: onlyifdoesntexist
Source: "..\README.md"; DestDir: "{app}"; Components: core; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Components: core; Flags: ignoreversion
Source: "..\assets\fastredirect.ico"; DestDir: "{app}"; Components: core; Flags: ignoreversion

; === Optional sample apps ===
Source: "..\dist\samples\*"; DestDir: "{app}\samples"; Components: samples; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\FastRedirect Studio"; Filename: "{app}\fastredirect_ui.exe"; IconFilename: "{app}\fastredirect.ico"
Name: "{group}\FastRedirect README"; Filename: "{app}\README.md"
Name: "{group}\{cm:UninstallProgram,FastRedirect}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\FastRedirect Studio"; Filename: "{app}\fastredirect_ui.exe"; IconFilename: "{app}\fastredirect.ico"; Tasks: desktopicon

[Registry]
; Optional Explorer right-click context menu for .exe files (HKCU so no admin required)
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirectLaunch"; ValueType: string; ValueName: ""; ValueData: "Launch with FastRedirect"; Tasks: explorerctx; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirectLaunch"; ValueType: string; ValueName: "Icon"; ValueData: """{app}\fastredirect.ico"""; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirectLaunch\command"; ValueType: string; ValueName: ""; ValueData: """{app}\fastredirect.exe"" launch ""%1"""; Tasks: explorerctx

[Run]
Filename: "{app}\fastredirect_ui.exe"; Description: "{cm:LaunchProgram,FastRedirect Studio}"; Flags: nowait postinstall skipifsilent

[Code]
const
  EnvKey = 'Environment';

procedure AddToUserPath(const Dir: string);
var
  OrigPath, NewPath: string;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, EnvKey, 'Path', OrigPath) then
    OrigPath := '';
  if Pos(';' + UpperCase(Dir) + ';', ';' + UpperCase(OrigPath) + ';') > 0 then
    Exit;
  if (OrigPath <> '') and (OrigPath[Length(OrigPath)] <> ';') then
    NewPath := OrigPath + ';' + Dir
  else
    NewPath := OrigPath + Dir;
  RegWriteExpandStringValue(HKEY_CURRENT_USER, EnvKey, 'Path', NewPath);
end;

procedure RemoveFromUserPath(const Dir: string);
var
  OrigPath, UpperOrig, UpperDir: string;
  P, DelLen: Integer;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, EnvKey, 'Path', OrigPath) then
    Exit;
  UpperOrig := ';' + UpperCase(OrigPath) + ';';
  UpperDir := ';' + UpperCase(Dir) + ';';
  P := Pos(UpperDir, UpperOrig);
  if P = 0 then Exit;
  DelLen := Length(Dir);
  if P > 1 then
  begin
    Delete(OrigPath, P - 1, DelLen + 1);
  end
  else
  begin
    Delete(OrigPath, 1, DelLen);
    if (Length(OrigPath) > 0) and (OrigPath[1] = ';') then
      Delete(OrigPath, 1, 1);
  end;
  RegWriteExpandStringValue(HKEY_CURRENT_USER, EnvKey, 'Path', OrigPath);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addtopath') then
    AddToUserPath(ExpandConstant('{app}'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    RemoveFromUserPath(ExpandConstant('{app}'));
end;
