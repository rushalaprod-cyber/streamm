; streamm - installateur Windows (Inno Setup 6)
; Compile par GitHub Actions : iscc /DAppVersion=1.0.0 /DStage=<dossier> streamm.iss

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef Stage
  #define Stage "..\..\dist\windows"
#endif

[Setup]
AppId={{6C1C7E3A-3B7A-4A0E-9D7B-5D2E5A1B7C11}
AppName=streamm
AppVersion={#AppVersion}
AppPublisher=rush
DefaultDirName={autopf}\streamm
DisableDirPage=yes
DefaultGroupName=streamm
DisableProgramGroupPage=yes
OutputBaseFilename=streamm-{#AppVersion}-windows-setup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
WizardStyle=modern
UninstallDisplayName=streamm
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"

[Tasks]
Name: "vbcable"; Description: "Installer VB-CABLE (périphérique audio virtuel lu par OBS et Discord). Donationware de VB-Audio, www.vb-cable.com"; GroupDescription: "Périphérique virtuel :"
Name: "aax"; Description: "Plugin AAX pour Pro Tools (non signé PACE : voir la documentation)"; GroupDescription: "Formats :"
Name: "startup"; Description: "Lancer le moteur streamm à l'ouverture de Windows (facultatif : le plugin le démarre lui-même)"; GroupDescription: "Moteur :"; Flags: unchecked

[Files]
Source: "{#Stage}\VST3\streamm.vst3\*"; DestDir: "{commoncf64}\VST3\streamm.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Stage}\AAX\streamm.aaxplugin\*"; DestDir: "{commoncf64}\Avid\Audio\Plug-Ins\streamm.aaxplugin"; Tasks: aax; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist
Source: "{#Stage}\streamm Engine.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Stage}\docs\*"; DestDir: "{app}\docs"; Flags: ignoreversion recursesubdirs skipifsourcedoesntexist
Source: "{#Stage}\VBCABLE\*"; DestDir: "{tmp}\VBCABLE"; Tasks: vbcable; Flags: ignoreversion recursesubdirs deleteafterinstall skipifsourcedoesntexist

[Icons]
Name: "{group}\streamm Engine"; Filename: "{app}\streamm Engine.exe"
Name: "{group}\Installation et utilisation"; Filename: "{app}\docs\INSTALLATION.md"
Name: "{userstartup}\streamm Engine"; Filename: "{app}\streamm Engine.exe"; Parameters: "--auto"; Tasks: startup

[Run]
; VB-CABLE : son propre installateur (fenêtre VB-Audio, bouton « Install Driver »), redémarrage conseillé ensuite
Filename: "{tmp}\VBCABLE\VBCABLE_Setup_x64.exe"; Tasks: vbcable; StatusMsg: "Installation de VB-CABLE (cliquer sur « Install Driver » dans la fenêtre VB-Audio)..."; Flags: waituntilterminated
Filename: "{app}\streamm Engine.exe"; Description: "Ouvrir le moteur streamm maintenant"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{sys}\taskkill.exe"; Parameters: "/F /IM ""streamm Engine.exe"""; Flags: runhidden; RunOnceId: "KillEngine"

[Code]
procedure CurStepChanged(CurStep: TSetupStep);
var
  Code: Integer;
begin
  if CurStep = ssInstall then
    Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM "streamm Engine.exe"', '', SW_HIDE, ewWaitUntilTerminated, Code);
end;
