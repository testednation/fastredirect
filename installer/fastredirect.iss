; FastRedirect Unified Installer (Inno Setup 7 / 6)
; Installs x64 + x86 runtime/proxy/injector support on 64-bit Windows, or native x86 on 32-bit Windows.

#ifndef AppVersion
  #define AppVersion "2.3.0"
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
Name: "explorerctx"; Description: "Add cascading 'FastRedirect' submenu to .exe right-click menu"; GroupDescription: "System Integration:"
Name: "uriprotocol"; Description: "Register fastredirect:// custom URI protocol handler"; GroupDescription: "System Integration:"
Name: "autostarttray"; Description: "Start FastRedirect Studio minimized in System Tray at sign-in"; GroupDescription: "System Integration:"; Flags: unchecked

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

; === Bundled lightweight companion bridges (VoidTools Everything SDK + UltraView2 loaders) ===
Source: "..\dist\Everything64.dll"; DestDir: "{app}"; Components: core; Check: Is64BitInstallMode; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\dist\Everything32.dll"; DestDir: "{app}"; Components: core; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\dist\ultraview2\*"; DestDir: "{app}\ultraview2"; Components: core; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist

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
; Optional cascading Explorer right-click submenu for .exe files (HKCU so no admin required)
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect"; ValueType: string; ValueName: "MUIVerb"; ValueData: "FastRedirect"; Tasks: explorerctx; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\fastredirect.ico"; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect"; ValueType: string; ValueName: "SubCommands"; ValueData: ""; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\01_LaunchMica"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Launch Modernized (Mica + GPU)"; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\01_LaunchMica"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\fastredirect.ico"; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\01_LaunchMica\command"; ValueType: string; ValueName: ""; ValueData: """{app}\fastredirect.exe"" launch ""%1"""; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\02_LaunchHud"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Launch with GPU HUD & Live Tweaker"; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\02_LaunchHud\command"; ValueType: string; ValueName: ""; ValueData: """{app}\fastredirect.exe"" launch --hud ""%1"""; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\03_LaunchXpD3D9"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Launch in XP D3D9 Mode"; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\03_LaunchXpD3D9\command"; ValueType: string; ValueName: ""; ValueData: """{app}\fastredirect.exe"" launch --backend d3d9 --force-xp-chrome ""%1"""; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\04_DeployProxy"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Deploy version.dll Proxy (Non-Destructive)"; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\04_DeployProxy\command"; ValueType: string; ValueName: ""; ValueData: """{app}\fastredirect.exe"" wrap ""%1"""; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\05_StaticPatch"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Static PE Patch (.fredir)"; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\05_StaticPatch\command"; ValueType: string; ValueName: ""; ValueData: """{app}\fastredirect.exe"" patch ""%1"""; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\06_Shortcut"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Create Modernized Desktop Shortcut"; Tasks: explorerctx
Root: HKCU; Subkey: "Software\Classes\exefile\shell\FastRedirect\shell\06_Shortcut\command"; ValueType: string; ValueName: ""; ValueData: """{app}\fastredirect.exe"" shortcut ""%1"""; Tasks: explorerctx

; Optional fastredirect:// URI protocol handler (HKCU)
Root: HKCU; Subkey: "Software\Classes\fastredirect"; ValueType: string; ValueName: ""; ValueData: "URL:FastRedirect Protocol"; Tasks: uriprotocol; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\fastredirect"; ValueType: string; ValueName: "URL Protocol"; ValueData: ""; Tasks: uriprotocol
Root: HKCU; Subkey: "Software\Classes\fastredirect\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\fastredirect.ico,0"; Tasks: uriprotocol
Root: HKCU; Subkey: "Software\Classes\fastredirect\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\fastredirect.exe"" --uri ""%1"""; Tasks: uriprotocol

; Optional System Tray autostart at sign-in
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "FastRedirectStudio"; ValueData: """{app}\fastredirect_ui.exe"" --tray"; Tasks: autostarttray; Flags: uninsdeletevalue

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
