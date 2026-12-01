; TaskHearing installer. Built by installer\build_installer.ps1 with Inno Setup 6.
; Two variants from this one file:
;
;   TaskHearing-Setup-<ver>.exe    /DWITH_MODELS: the program AND the root models, with its
;     + TaskHearing-Setup-<ver>-1.bin  -1.bin next to it (Whisper, Qwen, Silero, DeepFilterNet; ~4.8 GB)
;   TaskHearing-Update-<ver>.exe   the program only, to update a PC that already has the models
;
; Everything goes into the program folder (Program Files\TaskHearing); the models into
; models\base there (since 0.9.1; older versions put them in the data folder). For each model:
; - an existing copy is kept only if its SHA-256 matches the build's; missing or damaged -> replaced
; - read-only (the app never changes a root model; Laya lives in separate adapter files)
; - after installing, every model is hash-checked again; the result is in models\base\VERIFY.txt
; - removed with the program on uninstall (they belong to it)
; Run a newer installer to update: the same AppId upgrades in place. The data folder
; (%LOCALAPPDATA%\TaskHearing: database, key, Laya adapters, settings) is never written or removed.
;
; Also: Windows Firewall rules that block all network traffic, in and out, for every TaskHearing
; program (the app itself never needs the network). Removed again on uninstall.

;   TaskHearing-Setup-<ver>-web-auto.exe /DWEB_MODELS: the program and the small audio models; Setup
;                                  downloads Whisper and Qwen from Hugging Face (~4.4 GB) and
;                                  checks each file's SHA-256 before installing it. Fits a GitHub
;                                  release (2 GB per file). The downloads are Setup's only network use.

; Every variant carries two GPU engines (ggml + llama.cpp + whisper.cpp DLLs, same API) and
; installs the one that fits this PC (UseCuda below): CUDA for an NVIDIA RTX or GTX 16 card with
; driver 580 or newer, Vulkan for everything else (AMD Radeon, Intel Arc, older NVIDIA). Override
; with /GPU=cuda or /GPU=vulkan on the Setup command line.

#ifdef WEB_MODELS
  #define WITH_MODELS
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef Root
  #define Root ".."
#endif
#define Build Root + "\build\release"
#define Vk Root + "\third_party\engine_vulkan\bin"

[Setup]
AppId={{6F1E3B52-7C1D-4A8E-9B57-2D4C8E1A0F31}
AppName=TaskHearing
AppVersion={#AppVersion}
AppVerName=TaskHearing {#AppVersion}
AppPublisher=TaskHearing (runs only on this PC)
DefaultDirName={autopf}\TaskHearing
DisableProgramGroupPage=yes
DisableDirPage=auto
PrivilegesRequired=admin
; Tests only (installer\update_test.ps1): /CURRENTUSER installs without admin into a folder of your
; choice. The firewall rules need admin, so that mode has none.
PrivilegesRequiredOverridesAllowed=commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
OutputDir={#Root}\dist
#ifdef WEB_MODELS
OutputBaseFilename=TaskHearing-Setup-{#AppVersion}-web-auto
#elif defined(WITH_MODELS)
OutputBaseFilename=TaskHearing-Setup-{#AppVersion}
; Windows can't run a Setup.exe over ~4.2 GB, and this one is ~4.8 GB: the models go in
; TaskHearing-Setup-<ver>-1.bin next to it. Setup asks for that file if it is missing and installs
; nothing without it.
DiskSpanning=yes
DiskSliceSize=max
#else
OutputBaseFilename=TaskHearing-Update-{#AppVersion}
#endif
SetupIconFile={#Root}\src\app\icons\taskhearing.ico
UninstallDisplayIcon={app}\TaskHearing.exe
UninstallDisplayName=TaskHearing
Compression=lzma2/max
SolidCompression=yes
; The app must be closed to update it (the installer offers to close it).
AppMutex=Local\TaskHearing.App.Single
CloseApplications=yes
RestartApplications=no
WizardStyle=modern
SetupLogging=yes
#ifdef WEB_MODELS
; The downloaded models, so Windows' free-space check counts them.
ExtraDiskSpaceRequired=4400000000
#endif

[Messages]
#ifdef WEB_MODELS
WelcomeLabel2=This installs TaskHearing and downloads the speech and language models it needs from Hugging Face (about 4.4 GB, less if you already have them).%n%nEach file is checked before it is installed. After that, TaskHearing never uses the network.
FinishedLabel=TaskHearing is installed, with its models.
#elif defined(WITH_MODELS)
WelcomeLabel2=This installs TaskHearing and the speech and language models it needs (about 4 GB).%n%nEverything is in this one file: nothing is downloaded.
FinishedLabel=TaskHearing is installed, with its models.
#else
FinishedLabel=TaskHearing is updated.%n%nThis update has no models in it: on a new PC, or if TaskHearing says the models are missing, run TaskHearing-Setup.exe instead.
#endif

[InstallDelete]
; The GPU card changed since the last install: drop the other engine's DLLs.
Type: files; Name: "{app}\ggml-cuda.dll"; Check: not UseCuda
Type: files; Name: "{app}\cu*64_13.dll"; Check: not UseCuda
Type: files; Name: "{app}\ggml-vulkan.dll"; Check: UseCuda

[Files]
; The program: exe, Qt, ONNX runtimes, QML. Build leftovers and Qt's debugging and network plugins
; are left out, and so is the GPU engine (next).
Source: "{#Build}\src\app\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; \
  Excludes: "\.qt,\.rcc,\CMakeFiles,\TaskHearing_autogen,\meta_types,\qmltypes,\qmltooling,\tls,\networkinformation,*.exp,*.lib,*.pdb,*.ilk,*.cmake,*.cpp,\com.taskhearing.bridge.json,\ggml*.dll,\llama.dll,\whisper.dll,\parakeet.dll,\cu*64_13.dll"
; The GPU engine: one of two DLL sets with the same API, picked for this PC by UseCuda.
Source: "{#Build}\src\app\ggml*.dll"; DestDir: "{app}"; Flags: ignoreversion; Check: UseCuda
Source: "{#Build}\src\app\llama.dll"; DestDir: "{app}"; Flags: ignoreversion; Check: UseCuda
Source: "{#Build}\src\app\whisper.dll"; DestDir: "{app}"; Flags: ignoreversion; Check: UseCuda
Source: "{#Build}\src\app\parakeet.dll"; DestDir: "{app}"; Flags: ignoreversion; Check: UseCuda
Source: "{#Build}\src\app\cu*64_13.dll"; DestDir: "{app}"; Flags: ignoreversion; Check: UseCuda
Source: "{#Vk}\*.dll"; DestDir: "{app}"; Flags: ignoreversion; Check: not UseCuda
; Command-line tools (support, training): next to the app so they share its DLLs.
Source: "{#Build}\src\tools\th_db.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Build}\src\tools\th_train.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Build}\src\tools\th_laya.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Build}\src\tools\th_tasks.exe"; DestDir: "{app}"; Flags: ignoreversion
; Brave extension (loaded with "Load unpacked" from Settings > Brave).
Source: "{#Root}\extension\brave\*"; DestDir: "{app}\extension\brave"; Flags: ignoreversion recursesubdirs createallsubdirs
; Training (Phase 7): the worker runs on your own Python; it blocks the network itself.
Source: "{#Root}\trainer\*"; DestDir: "{app}\trainer"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "__pycache__"
Source: "{#Root}\bakeoff\data\llm_cases.jsonl"; DestDir: "{app}\bakeoff\data"; Flags: ignoreversion
Source: "{#Root}\bakeoff\data\slang_terms.txt"; DestDir: "{app}\bakeoff\data"; Flags: ignoreversion
#define LC Root + "\third_party\src\llama.cpp"
Source: "{#LC}\convert_lora_to_gguf.py"; DestDir: "{app}\third_party\src\llama.cpp"; Flags: ignoreversion
Source: "{#LC}\convert_hf_to_gguf.py"; DestDir: "{app}\third_party\src\llama.cpp"; Flags: ignoreversion
Source: "{#LC}\LICENSE"; DestDir: "{app}\third_party\src\llama.cpp"; Flags: ignoreversion
Source: "{#LC}\conversion\*"; DestDir: "{app}\third_party\src\llama.cpp\conversion"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "__pycache__"
Source: "{#LC}\gguf-py\gguf\*"; DestDir: "{app}\third_party\src\llama.cpp\gguf-py\gguf"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "__pycache__"
Source: "{#Root}\README.md"; DestDir: "{app}"; Flags: ignoreversion
; Voice recognition and the focus guard's face models (31 MB; CC BY 4.0, MIT, Apache-2.0: see
; MODEL-LICENSES.md). In both installers, so an update from 0.9.5 gets them too.
Source: "{#Root}\models\speaker\wespeaker_en_voxceleb_resnet34_LM.onnx"; DestDir: "{app}\models\speaker"; Flags: ignoreversion
Source: "{#Root}\models\vision\face_detection_yunet_2023mar.onnx"; DestDir: "{app}\models\vision"; Flags: ignoreversion
Source: "{#Root}\models\vision\face_landmarks.onnx"; DestDir: "{app}\models\vision"; Flags: ignoreversion
Source: "{#Root}\models\MODEL-LICENSES.md"; DestDir: "{app}\models"; Flags: ignoreversion
#ifdef WEB_MODELS
; The small audio models are inside; Whisper and Qwen were downloaded to {tmp} by the download page
; (only those missing or damaged here), so a model left out of the download is simply kept.
#include Root + "\build\installer\models_files_web.iss"
#elif defined(WITH_MODELS)
; The root models (already compressed: stored as they are). build_installer.ps1 writes this list
; with each file's SHA-256, so Setup can tell a good copy from a missing or damaged one.
#include Root + "\build\installer\models_files.iss"
#endif

[Icons]
Name: "{autoprograms}\TaskHearing"; Filename: "{app}\TaskHearing.exe"
Name: "{autodesktop}\TaskHearing"; Filename: "{app}\TaskHearing.exe"; Tasks: desktopicon

[Tasks]
Name: "desktopicon"; Description: "Desktop shortcut"; Flags: unchecked
#ifdef WEB_MODELS
Name: "safemodel"; Description: "Also download the smaller fallback model, Qwen3-1.7B (1.3 GB; for GPUs with less than 6 GB of memory)"
#endif

[Run]
Filename: "{app}\TaskHearing.exe"; Description: "Start TaskHearing"; Flags: nowait postinstall skipifsilent runasoriginaluser

[UninstallRun]
; The Brave connection points at this copy: remove it with the program.
Filename: "{app}\th_native_host.exe"; Parameters: "--uninstall"; Flags: runhidden; RunOnceId: "UnregisterBrave"

[Code]
const
  RulePrefix = 'TaskHearing: no network ';

function Programs: TArrayOfString;
begin
  SetArrayLength(Result, 6);
  Result[0] := 'TaskHearing.exe';
  Result[1] := 'th_native_host.exe';
  Result[2] := 'th_db.exe';
  Result[3] := 'th_train.exe';
  Result[4] := 'th_laya.exe';
  Result[5] := 'th_tasks.exe';
end;

procedure Netsh(const Params: String);
var
  Code: Integer;
begin
  if not Exec(ExpandConstant('{sys}\netsh.exe'), Params, '', SW_HIDE, ewWaitUntilTerminated, Code) then
    Log('netsh did not start: ' + Params)
  else
    Log(Format('netsh %s -> %d', [Params, Code]));
end;

procedure RemoveRules;
var
  P: TArrayOfString;
  I: Integer;
begin
  P := Programs;
  for I := 0 to GetArrayLength(P) - 1 do
  begin
    Netsh('advfirewall firewall delete rule name="' + RulePrefix + '(out) ' + P[I] + '"');
    Netsh('advfirewall firewall delete rule name="' + RulePrefix + '(in) ' + P[I] + '"');
  end;
end;

procedure AddRules;
var
  P: TArrayOfString;
  I: Integer;
  Exe: String;
begin
  RemoveRules;  // an update replaces them (the path may have changed)
  P := Programs;
  for I := 0 to GetArrayLength(P) - 1 do
  begin
    Exe := ExpandConstant('{app}\') + P[I];
    Netsh('advfirewall firewall add rule name="' + RulePrefix + '(out) ' + P[I] + '" dir=out action=block program="' + Exe + '" enable=yes profile=any');
    Netsh('advfirewall firewall add rule name="' + RulePrefix + '(in) ' + P[I] + '" dir=in action=block program="' + Exe + '" enable=yes profile=any');
  end;
end;

var
  GpuChecked, GpuCuda: Boolean;
  GpuWhy: String;

// The NVIDIA driver version from Windows' DriverVersion: 32.0.15.8180 -> 58180 (581.80).
function NvidiaDriver(const V: String): Integer;
var
  P: TArrayOfString;
  Last: String;
begin
  Result := 0;
  P := StringSplit(V, ['.'], stAll);
  if GetArrayLength(P) <> 4 then exit;
  Last := P[3];
  while Length(Last) < 4 do Last := '0' + Last;
  Result := StrToIntDef(Copy(P[2], Length(P[2]), 1) + Last, 0);
end;

// CUDA (the faster engine) only where it runs: an NVIDIA RTX or GTX 16 card (Turing or newer;
// CUDA 13 has nothing for older ones) with driver 580 or newer. Everything else gets Vulkan.
function UseCuda: Boolean;
var
  Locator, Wmi, Items, Item: Variant;
  I, Ver: Integer;
  Name, Pnp, Drv, Forced, Seen: String;
begin
  if GpuChecked then begin Result := GpuCuda; exit; end;
  GpuChecked := True;
  GpuCuda := False;
  Forced := Lowercase(ExpandConstant('{param:GPU|}'));
  if (Forced = 'cuda') or (Forced = 'vulkan') then
  begin
    GpuCuda := Forced = 'cuda';
    GpuWhy := 'chosen on the command line (/GPU=' + Forced + ')';
  end else
  begin
    Seen := '';
    try
      Locator := CreateOleObject('WbemScripting.SWbemLocator');
      Wmi := Locator.ConnectServer('.', 'root\CIMV2');
      Items := Wmi.ExecQuery('SELECT Name, PNPDeviceID, DriverVersion FROM Win32_VideoController');
      for I := 0 to Items.Count - 1 do
      begin
        Item := Items.ItemIndex(I);
        Name := Item.Name;
        Pnp := Item.PNPDeviceID;
        Pnp := Uppercase(Pnp);
        Drv := Item.DriverVersion;
        Log('GPU found: ' + Name + ' | ' + Pnp + ' | driver ' + Drv);
        if Seen = '' then Seen := Name else Seen := Seen + ', ' + Name;
        if Pos('VEN_10DE', Pnp) = 0 then continue;  // not NVIDIA
        Ver := NvidiaDriver(Drv);
        if (Pos('RTX', Uppercase(Name)) = 0) and (Pos('GTX 16', Uppercase(Name)) = 0) then
          GpuWhy := Name + ' is older than CUDA 13 supports'
        else if Ver < 58000 then
          GpuWhy := Format('%s has driver %d.%.2d; CUDA needs 580 or newer', [Name, Ver div 100, Ver mod 100])
        else
        begin
          GpuCuda := True;
          GpuWhy := Name;
          break;
        end;
      end;
    except
      Log('GPU check failed: ' + GetExceptionMessage);
    end;
    if (not GpuCuda) and (GpuWhy = '') then
      if Seen = '' then GpuWhy := 'no graphics card found' else GpuWhy := Seen;
  end;
  if GpuCuda then Log('GPU engine: CUDA, ' + GpuWhy) else Log('GPU engine: Vulkan, ' + GpuWhy);
  Result := GpuCuda;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo,
  MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var
  Engine: String;
begin
  if UseCuda then Engine := 'NVIDIA CUDA' else Engine := 'Vulkan (AMD, Intel and other graphics cards)';
  Result := MemoDirInfo + NewLine + NewLine +
    'GPU engine:' + NewLine + Space + Engine + NewLine + Space + GpuWhy;
  if MemoTasksInfo <> '' then Result := Result + NewLine + NewLine + MemoTasksInfo;
end;

function ModelsDir(Param: String): String;
begin
  Result := ExpandConstant('{app}\models\base');
end;

function TrainDir(Param: String): String;
begin
  Result := ExpandConstant('{localappdata}\TaskHearing\models\train');
end;

var
  ModelCopy, ModelKeep: TStringList;  // hashing a 2.5 GB model once is enough

// True if the model must be copied: missing, or not the exact file this Setup carries.
function NeedModel(Rel, Want: String): Boolean;
var
  F, Got: String;
begin
  if ModelCopy = nil then
  begin
    ModelCopy := TStringList.Create;
    ModelKeep := TStringList.Create;
  end;
  if ModelCopy.IndexOf(Rel) >= 0 then begin Result := True; exit; end;
  if ModelKeep.IndexOf(Rel) >= 0 then begin Result := False; exit; end;
  F := ModelsDir('') + '\' + Rel;
  if not FileExists(F) then
    Result := True
  else
  begin
    WizardForm.StatusLabel.Caption := 'Checking ' + Rel;
    try
      Got := Lowercase(GetSHA256OfFile(F));
    except
      Got := '';
    end;
    Result := Got <> Lowercase(Want);
    if Result then Log('Model replaced (damaged or different): ' + Rel)
    else Log('Model already in place: ' + Rel);
  end;
  if Result then ModelCopy.Add(Rel) else ModelKeep.Add(Rel);
end;

#ifdef WITH_MODELS
function VerifyModels(var Report: String): Boolean;
var
  Lines: TArrayOfString;
  I, Sp, Bad, Checked: Integer;
  Want, Rel, Got, F: String;
begin
  Result := False;
  Bad := 0;
  Checked := 0;
  Report := '';
  if not LoadStringsFromFile(ModelsDir('') + '\SHA256SUMS.txt', Lines) then
  begin
    Report := 'SHA256SUMS.txt is missing';
    exit;
  end;
  for I := 0 to GetArrayLength(Lines) - 1 do
  begin
    Sp := Pos('  ', Lines[I]);
    if Sp = 0 then continue;
    Want := Lowercase(Copy(Lines[I], 1, Sp - 1));
    Rel := Copy(Lines[I], Sp + 2, Length(Lines[I]));
    F := ModelsDir('') + '\' + Rel;
    WizardForm.StatusLabel.Caption := 'Checking ' + Rel;
#ifdef WEB_MODELS
    // The fallback model is optional in the web installer.
    if (not FileExists(F)) and (Pos('qwen3-1.7b', Rel) = 1) and not WizardIsTaskSelected('safemodel') then
      continue;
#endif
    if not FileExists(F) then
    begin
      Report := Report + 'MISSING  ' + Rel + #13#10;
      Bad := Bad + 1;
    end else
    begin
      Got := Lowercase(GetSHA256OfFile(F));
      Checked := Checked + 1;
      if Got <> Want then
      begin
        Report := Report + 'CHANGED  ' + Rel + #13#10;
        Bad := Bad + 1;
      end;
    end;
  end;
  if Bad = 0 then
    Report := Format('OK  %d files match the installer''s SHA-256 list', [Checked]) + #13#10
  else
    Report := Format('PROBLEM  %d of %d files do not match', [Bad, Bad + Checked]) + #13#10 + Report +
      'Run TaskHearing-Setup.exe again: it replaces them.' + #13#10;
  Result := Bad = 0;
end;
#endif

#ifdef WEB_MODELS
var
  DownloadPage: TDownloadWizardPage;

procedure InitializeWizard;
begin
  DownloadPage := CreateDownloadPage('Downloading the models',
    'From Hugging Face. Each file is checked (SHA-256) before it is installed.', nil);
end;

// Queue one model unless a good copy is already installed (same check as the full Setup).
procedure AddModel(Rel, Url, Sha: String);
begin
  if NeedModel(Rel, Sha) then DownloadPage.Add(Url, ExtractFileName(Rel), Sha)
  else Log('No download needed: ' + Rel);
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID <> wpReady then exit;
  DownloadPage.Clear;
  // build_installer.ps1 writes the AddModel calls (URL + SHA-256 for each model).
  #include Root + "\build\installer\models_downloads_web.iss"
  DownloadPage.Show;
  try
    try
      DownloadPage.Download;  // raises if a download fails or its SHA-256 is wrong
    except
      if DownloadPage.AbortedByUser then
        Log('Download cancelled')
      else
        SuppressibleMsgBox('A model could not be downloaded: ' + AddPeriod(GetExceptionMessage) + #13#10#13#10 +
          'Check the internet connection and press Install again. Nothing has been installed yet.',
          mbCriticalError, MB_OK, IDOK);
      Result := False;
    end;
  finally
    DownloadPage.Hide;
  end;
end;
#endif

// Before anything is installed: a copy of your database, its log and its key in
// data\backups\before-<version>-<time>\ (the app is closed, so the copy is complete). The data
// folder itself is never changed by Setup; this is only a safety copy.
procedure BackupData;
var
  Src, Dst: String;
  Names: TArrayOfString;
  I: Integer;
begin
  Src := ExpandConstant('{localappdata}\TaskHearing\data');
  if not FileExists(Src + '\taskhearing.db') then exit;
  Dst := Src + '\backups\before-{#AppVersion}-' + GetDateTimeString('yyyymmdd-hhnnss', '-', '-');
  if not ForceDirectories(Dst) then begin Log('Data backup: could not create ' + Dst); exit; end;
  SetArrayLength(Names, 4);
  Names[0] := 'taskhearing.db';
  Names[1] := 'taskhearing.db-wal';
  Names[2] := 'taskhearing.db-shm';
  Names[3] := 'taskhearing.key';
  for I := 0 to 3 do
    if FileExists(Src + '\' + Names[I]) then
      if FileCopy(Src + '\' + Names[I], Dst + '\' + Names[I], False) then Log('Data backup: ' + Names[I])
      else Log('Data backup FAILED: ' + Names[I]);
end;

procedure CurStepChanged(CurStep: TSetupStep);
#ifdef WITH_MODELS
var
  Report: String;
#endif
begin
  if CurStep = ssInstall then BackupData;
  if CurStep <> ssPostInstall then exit;
  AddRules;
#ifdef WITH_MODELS
  if not VerifyModels(Report) then
    SuppressibleMsgBox('Some model files are not as expected:' + #13#10#13#10 + Report, mbError, MB_OK, IDOK);
  SaveStringToFile(ModelsDir('') + '\VERIFY.txt', Report, False);
  Log(Report);
#endif
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then RemoveRules;
end;
