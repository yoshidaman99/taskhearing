# TaskHearing development log

Phase-by-phase build notes, measurements and commands. Paths are relative to the repo root. The user-facing overview is the [README](../README.md).

Local AI listener + task organizer. Plan: [PLAN.md](../PLAN.md). Model choices: [bakeoff/RESULTS.md](../bakeoff/RESULTS.md).

## Build

Needs Visual Studio 2022 Build Tools (C++ workload). No other installs.

The desktop app also needs Qt 6.8 LTS (LGPL, ~2 GB, one time, into `third_party/qt`). Without it, everything else still builds:

```powershell
bakeoff\.venv\Scripts\python.exe -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O third_party\qt
```

```powershell
.\build.ps1          # Release build + unit tests
.\build.ps1 -Debug   # Debug build with AddressSanitizer + unit tests
```

## Phase 1: audio core (`src/audio`)

| Piece | File | Status |
|---|---|---|
| Mic capture (WASAPI, event-driven, real-time thread priority) | `wasapi_capture.cpp` | ✓ tested live (EarPods) |
| All computer audio ("them", loopback of the default output) | `wasapi_capture.cpp` | ✓ builds; same path as app capture |
| One app's audio only (Windows 11 process loopback, whole process tree) | `wasapi_capture.cpp` | ✓ tested live: only the target process was captured while Brave played |
| Silence filled on loopback so Me/Them timelines line up | `wasapi_capture.cpp` | ✓ 13.2 s timeline for 13.2 s of recording |
| Any rate/format → 16 kHz mono (polyphase resampler, > 50 dB alias rejection) | `resampler.cpp` | ✓ unit tested 48k / 44.1k / 16k |
| Lock-free ring buffer, no allocation in the audio thread | `ring_buffer.h` | ✓ unit tested |
| Speech detection: Silero VAD v5 (ONNX Runtime, CPU, 0.1 ms per 32 ms frame); energy VAD as fallback | `silero_vad.cpp`, `vad.cpp` | ✓ unit tested on a real recording + hiss; ✓ live |
| Speech segments with pre-roll, pause bridging, 25 s cap | `segmenter.cpp` | ✓ unit tested |
| Skips virtual mics (NVIDIA Broadcast) by default | `th_record.cpp` | ✓ |
| AI noise removal: DeepFilterNet3 per speech segment (16k → 48k → denoise → 16k), CPU 30× real time or Intel iGPU (DirectML) 5× | `deep_filter.cpp`, `fft.cpp` | ✓ matches the reference to 57 dB; 5 dB noisy speech → 15.7 dB; Whisper transcript exact |
| Echo cancellation | — | not started (you use a headset, so low priority) |
| Reconnect when a device is unplugged / default changes | — | not started (currently stops with a clear message) |

## Try it

```powershell
.\build\release\src\tools\th_record.exe --list
.\build\release\src\tools\th_record.exe                      # mic = me, all computer audio = them
.\build\release\src\tools\th_record.exe --app brave.exe      # mic + only Brave
```

Segments go to `recordings\<date_time>\` as 16 kHz WAV files (noise already removed) plus `segments.jsonl`.

```powershell
.\build\release\src\tools\th_record.exe --denoise gpu --keep-noisy   # denoise on the Intel iGPU, keep originals too
.\build\release\src\tools\th_denoise.exe in.wav out.wav --bench        # denoise one file, show speed
```

## Phase 2: GPU engine (`src/engine`)

One process runs Whisper (whisper.cpp) and Qwen3.5-4B (llama.cpp) on one shared ggml + CUDA build.

| Piece | File | Status |
|---|---|---|
| Whisper large-v3-turbo q5_0 on CUDA, one state reused, slang-list prompt | `asr_whisper.cpp` | ✓ |
| Encoder trimmed to the segment length (30 s window costs ~540 ms here) | `asr_whisper.cpp` | ✓ 214 ms median vs 631 ms; WER 13.2% vs 12.3% on the 29 read clips |
| Loop guard: "aim bet aim bet aim bet" → retry with full encoder, then collapse | `asr_whisper.cpp` | ✓ unit tested |
| Qwen3.5-4B IQ4_XS, flash attention, q8_0 cache, LoRA slots `laya` / `tasks` (empty until Phase 3) | `llm_qwen.cpp` | ✓ ~20–30 tokens/s |
| JSON grammar checked only when the greedy token is rejected (full-vocab filtering was 4 tokens/s) | `llm_qwen.cpp` | ✓ |
| GPU scheduler: one GPU thread, speech before text, speech preempts an answer between tokens | `gpu_scheduler.cpp` | ✓ unit tested (< 50 ms wait) |
| VRAM budget: Auto picks Max (4B) / Safe (1.7B) / ASR only to stay under 4 GB and leave 400 MB free | `engine.cpp` | ✓ |
| Watchdog: this program's GPU use (DXGI) + card free memory every 5 s | `vram.cpp`, `engine.cpp` | ✓ |
| Preload + warm-up of both models before "Listening" | `engine.cpp` | ✓ ready in ~10 s |

Measured (RTX 3050 6 GB, Max profile):

| Test | Delay end of speech → text | Whisper | Laya cleanup | GPU use (peak) |
|---|---|---|---|---|
| Live: Windows voice through app loopback, 3 sentences | median 1.11 s, worst 1.16 s | 178 ms | 1.3 s | 3898 MB |
| `five.wav` (8 read lines incl. slang) at real-time pace | median 1.17 s, worst 1.97 s (loop retry) | 193 ms | 1.1 s | 3898 MB |

Goal was < 1.5 s and ≤ 4 GB. Most of the delay is the 0.6 s of silence the segmenter waits for before it closes a sentence.

```powershell
.\build\release\src\tools\th_listen.exe                     # mic + all computer audio, live transcript + Laya
.\build\release\src\tools\th_listen.exe --app brave.exe     # only Brave
.\build\release\src\tools\th_listen.exe --wav clip.wav      # play a file at real-time pace
```

Other options: `--no-mic`, `--no-them`, `--pid N`, `--no-laya`, `--no-save`, `--profile auto|max|safe|asr`, `--encoder trim|full`, `--seconds N`, `--batch DIR --batch-out out.jsonl`. Library logs go to `%LOCALAPPDATA%\TaskHearing\logs\engine.log`.

One-time engine build (already done; re-run only after updating `third_party/src`): `.\third_party\build_engine_deps.ps1` (llama.cpp b12738 + whisper.cpp b5907, CUDA sm_86, all network features off).

## Phase 3: Laya v1 (`src/laya`)

Laya cleans every sentence and learns from your corrections from the very next sentence, with no training run. (Training the LoRA adapter is Phase 7.)

| Piece | File | Status |
|---|---|---|
| Every sentence stored: raw (what Whisper heard, never thrown away), Laya's clean version, correct/wrong flag, your verdict | `store.cpp` | ✓ SQLite built into Windows (winsqlite3), nothing to ship |
| "Send to Laya": the **Fix** button in the app (Live view, Ctrl+L), or `th_laya fix <number> "what I said"` | `memory.cpp`, `th_laya.cpp` | ✓ works while `th_listen` runs; the next sentence uses it |
| Word diff of each fix → rules. **heard** (Whisper wrote "eon" for "ion"): a hint to Laya. **keep** (Laya turned "ion" into "I don't"): fixed back in code | `memory.cpp` | ✓ unit tested; rewrites and grammar-only edits stay examples, not rules |
| Same heard-fix sent twice → "always" (replaced in code) | `memory.cpp` | ✓ |
| The 5 most similar past fixes go into Laya's prompt (character-trigram TF-IDF, < 1 ms) | `memory.cpp` | ✓ |
| Yes/no check before a hint swaps a real word ("on the website" stays) | `laya.cpp` | ✓ 3 of 4 wrong swaps stopped |
| Words from your fixes (and `th_laya vocab add`) are given to Whisper too | `th_listen.cpp` | ✓ after fixing "Eon" once, Whisper heard "Ion" itself on the rerun |
| Filler/noise-tag code pass after Laya (Phase 0: the model leaves um/uh in 20% of lines) | `text.cpp` | ✓ |
| Your data lives in `%LOCALAPPDATA%\TaskHearing`, never in the program folder | `files.cpp` | ✓ |
| Root models: SHA-256 recorded and set read-only; an adapter loads only on the exact root it was trained on | `files.cpp`, `app_setup.cpp` | ✓ unit tested (first hash of Qwen: 4.8 s, then cached) |
| Laya-Lite (instant correct/wrong flag on the iGPU) | — | moved to Phase 7 (needs PyTorch and your corrections to train on) |

Measured with `th_laya eval` (Qwen3.5-4B, 14 cases from Phase 0's real mishearings and slang; each case corrects one line, then tries a *different* line with the same mistake):

| | Result |
|---|---|
| Mistake fixed on the next similar line | **10/10** after one correction (4/10 before) |
| Real words left alone (e.g. "the website", "trip to Chicago", "a cab") | 3/4: "See you next year" still became "next Tuesday" after teaching year → Tuesday |
| All 10 corrections loaded at once | 13/14 (no fix leaks into unrelated lines) |
| Laya time per line | ~0.6–0.85 s, +0.1–0.4 s when a rule needs the yes/no check |
| Live pipeline (`five.wav`), saving + Laya on | median delay 0.98–1.00 s, worst 1.20 s |

If a rule misfires, turn it down: `th_laya rules`, then `th_laya rule <id> off`.

```powershell
.\build\release\src\tools\th_laya.exe list                    # last sentences with their numbers
.\build\release\src\tools\th_laya.exe fix 12 "Ion even know why the meeting got pushed." --note "ion = I don't"
.\build\release\src\tools\th_laya.exe ok 13                   # mark correct
.\build\release\src\tools\th_laya.exe teach "tell kira" "Tell Kiara"   # teach without a recorded line
.\build\release\src\tools\th_laya.exe rules                   # rule 3 -> hint | always | off: th_laya rule 3 off
.\build\release\src\tools\th_laya.exe vocab add Kiara         # names/slang for Whisper
.\build\release\src\tools\th_laya.exe try "eon think so"      # run Laya on one line (--show-prompt)
.\build\release\src\tools\th_laya.exe eval                    # the Phase 3 check above
.\build\release\src\tools\th_laya.exe export train.jsonl      # training data for Phase 7 (fixes weigh 10x)
.\build\release\src\tools\th_laya.exe status                  # data folder, root hashes, adapter versions
```

## Phase 4: tasks, calendar and the app (`src/tasks`, `src/pipeline`, `src/notify`, `src/app`)

`build\release\src\app\TaskHearing.exe` loads every model at start (status line: *Listener ✓ · Laya ✓ · Tasks ✓ · Noise filter ✓ · Ready*), then lives in the tray so alarms keep working when the window is closed.

| Piece | File | Status |
|---|---|---|
| **Live**: each sentence as Laya cleaned it (what Whisper heard underneath when the words differ), Me/Them, **Fix** → Send to Laya (Ctrl+L = last line) | `LivePage.qml`, `pipeline/listener.cpp` | ✓ |
| **Task organizer**: reads the last ≤ 60 lines every ~2 min of conversation and at Stop; copies the "when" words, C++ turns them into dates | `tasks/extractor.cpp`, `tasks/dates.cpp` | ✓ F1 **87.5**, due dates **9/9** (same as Phase 0) |
| **Task Inbox**: nothing reaches your list or calendar until you Accept (A), Edit (E) or Reject (R); repeats and rejected tasks don't come back | `InboxPage.qml`, `tasks/planner.cpp` | ✓ |
| **Tasks**: add with a plain-words date ("friday 3pm"), done, edit, lock (the AI never changes it), overdue in red | `TasksPage.qml` | ✓ |
| **Calendar**: month + day agenda + next 7 days, repeating events (daily/weekly/weekdays/monthly/yearly), reminders per event | `CalendarPage.qml`, `tasks/recurrence.cpp` | ✓ |
| **Alarms**: 1 day / 1 hour / 10 min before by default; missed ones (≤ 12 h) still ring; snooze 5 / 15 / 60 min, tonight, tomorrow; "keep reminding every 2 min until I answer" | `planner.cpp`, `AlarmBanner.qml` | ✓ unit tested |
| **Windows toasts** with a snooze choice + Snooze + Done (C++/WinRT, app id registered per user in HKCU, no admin) | `notify/toast.cpp` | ✓ shown by Windows; the button click path is built but not yet clicked by a person |
| **.ics** import/export (Google/Outlook/Apple files; no account, no sync) | `tasks/ics.cpp` | ✓ round trip + Google-style import tested |

**Done when** "meeting → suggested tasks → accepted → on calendar with alarm": `th_tasks e2e` plays `tests/data/meeting.wav` (made with `tests/data/make_meeting_wav.ps1`, Windows voices) through the real pipeline → **PASS**. 4 correct suggestions (*Send budget report to Dana*, due Friday; *Book dentist appointment*, Mon 10:30; *Update project slides*, tomorrow 09:00; *Meet to review everything*, Tue 15:00) → accepted → on the calendar with reminders → the 10-minute alarm rings once, and again after a 5-minute snooze. 37 s of audio took 21 s. The app itself, fed the same file (`--wav ... --start`), put the same 4 in its Inbox.

```powershell
.\build\release\src\app\TaskHearing.exe                       # the app (Ctrl+1..6 screens, Ctrl+Space start/stop, Ctrl+Shift+D park a thought)
.\build\release\src\app\TaskHearing.exe --no-engine           # tasks and calendar only, opens instantly
.\build\release\src\tools\th_tasks.exe eval                    # task extraction vs the Phase 0 answer key
.\build\release\src\tools\th_tasks.exe e2e --data $env:TEMP\th_e2e   # the Phase 4 check above, kept out of your data
.\build\release\src\tools\th_tasks.exe toast                   # show one alarm toast and print the button you press
.\build\release\src\tools\th_tasks.exe inbox                   # also: tasks | cal 7 | import file.ics | export file.ics
```

App options: `--data DIR`, `--wav FILE [--fast]` (Start plays a file), `--start`, `--screenshot DIR [--wait N]` (saves every screen as a PNG, for checks).

## Phase 5: focus and ADHD tools (`src/focus`, `src/app/focus_controller.cpp`)

The app now opens on **Today** (Ctrl+1). Screens: Today · Live · Task Inbox · Tasks · Calendar · Settings (Ctrl+1..6).

| Piece | Where | Status |
|---|---|---|
| **Top 3 today**: pick at most three tasks for the day ("Pick a task" lists the most urgent first); the rest stays out of sight | `TodayPage.qml`, `focus/focus.cpp` | ✓ |
| **Now card**: a small always-on-top window with the current task, its next step, a countdown ring, Step done / Just start 5 min / +5 / Stop / Park. Drag it anywhere and it stays there; double-click opens the app; the tray menu brings it back | `NowCard.qml` | ✓ |
| **Break it down**: the "tasks" adapter suggests 3–8 steps of 5–15 min, the first one ≤ 2 min and verb-first; you edit, add and delete steps | `focus/breakdown.cpp`, `TaskDetailDialog.qml` | ✓ 8/8 first steps small, 51/51 steps ≤ 20 min, ~4 s each |
| **First 2 minutes** step and **Just start 5 minutes** | Today, Now card | ✓ |
| **Focus Time**: 15 / 25 / 45 / custom minutes, break timer, a visual ring. When the time is up it ends with a chime and a toast. **Flow mode** keeps the timer going quietly; after 90 minutes of focus you get a gentle "stand up" reminder either way | `focus_controller.cpp`, `FocusRing.qml` | ✓ |
| **Estimate vs actual**: minutes spent in Focus Time per task; after 3 finished tasks "You usually take 1.6× your estimate" | `Focus::estimate_hint` | ✓ unit tested |
| **Parking lot**: **Ctrl+Shift+D anywhere in Windows** opens a one-line popup; Enter saves and puts you back in the app you were using. Parked thoughts become tasks with one click | `ParkingPopup.qml`, `main.cpp` (RegisterHotKey) | ✓ |
| **Transition alerts**: a heads-up 10 and 2 minutes before the next timed event (the 10-minute toast is skipped when the event already has a 10-minute alarm) | `checkTransitions` | ✓ fired once per event |
| **Done** sound + a small burst animation; **gentle streak**: a day counts with a task done or 5+ focus minutes, and up to 2 missed days only pause it | `sound.cpp`, `Focus::streak` | ✓ unit tested |
| **Study-with-me** sound: soft looping brown noise, made in code (nothing to download) | `notify/sound.cpp` | ✓ |
| **Settings → What the app listens to**: pick the **microphone** (me) and the **speaker/headphones** whose sound is "them", or **one app only** (e.g. brave.exe), or turn either **off**. Applies the next time you press Start | `SettingsPage.qml`, `pipeline/listener.cpp` | ✓ lists 3 mics / 4 speakers here |

Tests: `test_focus` 40/40 (Top 3 limits, steps, sessions, estimate hint, streak pauses, parking, once-only keys, settings). The Brave site blocker comes in Phase 6.

```powershell
.\build\release\src\tools\th_tasks.exe breakdown "Write the quarterly report" "Clean the garage"   # try Break it down from the console
```

Screenshots: `docs/phase5/` (today.png, now_card.png, parking.png, settings.png).

## Phase 6: Brave extension (`extension/brave`, `src/bridge`)

The extension talks to TaskHearing through **Native Messaging**: Brave starts `th_native_host.exe` itself and they exchange small JSON messages over stdin/stdout. **No network port is opened**, not even on localhost. The helper reads and writes the same database as the app, and the app picks up every change on its next refresh, so the two programs never talk to each other directly.

| Piece | Where | Status |
|---|---|---|
| **Popup**: the Now task with a countdown ring, Focus / Just start 5 min / +5 / Stop / Done, Top 3 with tick boxes, all open tasks (+ Top 3), today's calendar, quick add with a plain-words date, park a thought, Inbox count | `popup.html/.js/.css` | ✓ checked in a browser with stubbed Brave APIs |
| **Badge**: tasks due today or overdue; the tooltip shows the Now task | `background.js` | ✓ |
| **Reminders as Brave notifications**: every alarm the app rings is mirrored | `native_host.cpp` (`new_alarms`) | ✓ protocol test |
| **Site blocker** during Focus Time (declarativeNetRequest). The site list lives in the app: Settings → Brave. Blocked sites show a calm "this can wait" page with your task and the time left. If you decline the optional "all sites" permission, the site is simply blocked instead | `background.js`, `blocked.html` | ✓ rules built; not yet tried in Brave |
| **Listen to this tab's meeting**: the app starts listening to Brave's sound only | `listen_request` setting → `AppController::handleBridgeRequests` | ✓ built |
| **Helper** registration for this Windows user only (HKCU, Brave and Chrome keys). Use the Settings → Brave → **Connect Brave** button, or the commands below | `th_native_host --install / --uninstall / --status` | ✓ |

The extension's ID is fixed (`pincfjknfphfadpelhffbfidkaofnkgc`) by the public `key` in `manifest.json`, so the helper only answers this extension.

**Set up once**
1. TaskHearing → Settings → Brave → **Connect Brave**, or run `.\build\release\src\app\th_native_host.exe --install`.
2. In Brave, open `brave://extensions`, turn on **Developer mode**, click **Load unpacked** and pick the `extension\brave` folder.
3. Click the TaskHearing button in Brave's toolbar (pin it), or press Alt+Shift+T.

```powershell
python tests\bridge_test.py .\build\release\src\app\th_native_host.exe $env:TEMP\th_bridge   # plays Brave's side: 15 checks
.\build\release\src\app\th_native_host.exe --status          # what is registered, is the app running
.\build\release\src\app\th_native_host.exe --once            # print the state the extension would get
```

Done when "tasks visible and updated in Brave with no network port": the helper side passes `tests/bridge_test.py` (15/15). That includes a change made in the app showing up within about a second, and the helper closing when Brave does. You still need to load the extension and see it in your own Brave. Screenshot: `docs/phase6/popup.jpg`.

## Phase 7: training Laya and the task organizer (`trainer/`, `src/train`, `src/app/train_controller.cpp`)

The root model is never changed. Training makes a small LoRA adapter (about 40 MB) for the **laya** or **tasks** slot. Every version is kept in `%LOCALAPPDATA%\TaskHearing\adapters\<slot>\vNNN\`, and an adapter only loads on the exact base model it was trained on (SHA-256 check).

| Step | What happens | Where |
|---|---|---|
| **Export** | Builds the exact prompts the app sends (same instructions, same chat format), so training matches real use. Laya gets 100 seed pairs, every line you fixed (counted 10×) and lines you marked correct. Tasks get 30 seed conversations plus Inbox suggestions you accepted (as you edited them) or rejected. The held-out test cases are always left out | `train.cpp` (`export_laya`, `export_tasks`) |
| **Train** | QLoRA (4-bit base, rank 16) on the GPU, capped at 4 GB (peak about 2.8 GB measured). The 248k-word embedding table stays on the CPU, and the output layer is a 4-bit copy used only for the answer tokens. The app releases the GPU first and loads it again afterwards. Converts the result to GGUF for llama.cpp | `trainer/train_lora.py`, `run_worker` |
| **Gate** | The new adapter and the current one are scored in the same process on the 20 Phase 0 cases they never trained on. Laya: word accuracy (may drop 1 point at most), and your fixes must still come out right. Tasks: F1 (may drop 2 points at most) | `gate.cpp` |
| **Hot swap** | If it passes, the slot switches to the new file inside the running engine (`Llm::set_adapter`), with no restart. If it fails, it is kept and marked "rejected" | `train_controller.cpp` |
| **Rollback** | Settings → Training → **Use this** on any version (or **Use no adapter**). The switch is live. `history.tsv` records every switch | `activateVersion`, `set_active` |
| **Auto-train** | Runs on its own when you are plugged in, not listening, idle for 15 minutes (optionally only 1–6 am) and have at least N new examples since the last version (20 by default). A failed run is not retried for 6 hours | `trainTick` |

**One-time setup** (already done on this PC): Python with `torch` (CUDA), `transformers`, `peft`, `bitsandbytes`, `safetensors`; the Hugging Face copy of Qwen3.5-4B re-split into ~512 MB files so it loads on 16 GB of RAM:

```powershell
python trainer\prepare_base.py models\train\Qwen3.5-4B models\train\Qwen3.5-4B-small
```

```powershell
.\build\release\src\tools\th_train.exe status                 # ready? versions per slot
.\build\release\src\tools\th_train.exe run laya               # export -> train -> gate -> keep (+ activate if passed)
.\build\release\src\tools\th_train.exe list
.\build\release\src\tools\th_train.exe activate laya v001     # or "none"; a running app swaps it live
.\build\release\src\tools\th_train.exe gate tasks v002        # score a kept version against the active one
```

Close the app, or stop listening, before `th_train run`: training needs the GPU. The app's **Train now** button handles this for you.

Done when "train → gate → hot-swap with no restart; rollback works": checked in one running app with the scratch data folder. The task organizer trained (5 min), passed the gate (F1 87.5 → 93.8), went live as v001 and was rolled back to no adapter, with no restart. Re-run it with:

```powershell
.\build\release\src\app\TaskHearing.exe --data $env:TEMP\th_train_test --train-selftest tasks $env:TEMP\th_train_test\selftest.txt
```

Seed-only adapters are a starting point. The real gains come once your own fixes and Inbox reviews are in the data.

Deferred until there are real recordings and corrections: Whisper LoRA and Laya-Lite on the iGPU.

## Phase 8: hardening and installer (`src/laya/db.cpp`, `trainer/netguard.py`, `installer/`, `tests/soak.py`)

| What | How | Check |
|---|---|---|
| **Encrypted database** | `data\taskhearing.db` is SQLite3 Multiple Ciphers in SQLCipher 4 format (AES-256 + HMAC on every page). The 256-bit key is random and wrapped with Windows DPAPI in `data\taskhearing.key`: only your Windows login on this PC can unlock it. Copy both files to another PC and they stay locked. A database made by an older build is encrypted in place the first time it opens (the temporary plain copy is overwritten, then deleted). Temporary tables stay in memory, and deleted rows are overwritten | `th_laya_tests` (no readable text in the file or the WAL, plain → encrypted, wrong key refused), `th_db status` |
| **No plain copies** | Training exports (`data\train\*_train.jsonl`, your transcripts as text) are overwritten and deleted as soon as the trainer finishes, whatever the result; any left by a crash are cleared when the app starts. The soak log holds numbers only | |
| **No network** | The installer adds Windows Firewall rules that block all traffic, in and out, for every TaskHearing program. Training runs on your own Python, so the worker blocks the network itself (`trainer/netguard.py`, also for the llama.cpp converter it starts) | `python tests\netguard_test.py` |
| **Memory errors** | The four core test suites under AddressSanitizer (`.\build.ps1 -Debug`): 229 checks, no reports | |
| **Leaks + 8-hour soak** | `tests\soak.py` runs the real app on a separate data folder and plays `tests\data\meeting.wav` again and again in real time through Whisper → Laya → tasks → database. Every minute: own RAM, commit, handles, threads, CPU, GPU memory, delay. Passes if RAM < 1.5 GB, GPU ≤ 4 GB, 95% of lines within 1.5 s, no growth in memory or handles after the warm-up, and no 5-minute gap in the text | `python tests\soak.py` |
| **Installers** | `TaskHearing-Setup-<ver>.exe` + `TaskHearing-Setup-<ver>-1.bin` (keep the two together: Windows can't run a Setup.exe over 4.2 GB, and this one is 4.8 GB): the program **and** the root models, into Program Files (admin, for the firewall rules). The models sit in `Program Files\TaskHearing\models\base`, read-only. A copy already there is kept only if its SHA-256 matches; a missing or damaged one is replaced. Every file is checked again after installing (`VERIFY.txt`). `TaskHearing-Update-<ver>.exe` (490 MB): the program only, for a PC that already has the models. Run a newer one to update in place. Your data folder is never written, and uninstalling leaves it |

```powershell
.\installer\build_installer.ps1            # dist\TaskHearing-Setup-<ver>.exe + -1.bin (program + models); -AppOnly: dist\TaskHearing-Update-<ver>.exe
.\build\release\src\tools\th_db.exe status # where the database is, encrypted or not, key unlocks or not
python tests\soak.py --minutes 15          # quick soak; no option = 8 hours
```

Done when "update installs without touching Laya or the base models": `.\installer\update_test.ps1` passes 21/21 in a throwaway folder. It installs the models pack (8 files, hash check OK, read-only), then program 0.8.0, then your data (encrypted database, DPAPI key, the Phase 7 Laya v001 adapter), then the 0.8.1 update over it. All 32 data files are byte-for-byte the same afterwards. The installed `th_laya` runs Laya on the GPU with the pack's model and that adapter, before and after the update. Running the models pack again rewrites nothing, and uninstalling leaves all 32 files. The test installs per-user without admin, so the firewall rules are only added by a normal (elevated) install.

15-minute soak (`python tests\soak.py --minutes 15`): own RAM 0.86 GB, GPU 3.95 GB, 256 lines with p95 delay 0.70 s (max 0.75 s), flat memory and handles. Commit is about 6 GB (CUDA reserves address space it does not touch) and working set about 3.3 GB (mapped model files and the cuBLAS DLLs). Neither counts against the 1.5 GB target, which is the app's own memory.

Installed layout: the program in `C:\Program Files\TaskHearing\` (the tools `th_db`, `th_train`, `th_laya`, `th_tasks` sit next to the app) with the root models in `models\base\` there (since 0.9.1). Your data stays in `%LOCALAPPDATA%\TaskHearing\`: `data\` (database + key), `adapters\` (Laya), `bridge\` (the Brave manifest), and `models\train\` if you train. Installs before 0.9.1 kept the root models in `%LOCALAPPDATA%\TaskHearing\models\base\`; the app still finds them there.

## Phase 9: audio leftovers (`src/audio/echo_guard.cpp`, `src/audio/live_source.cpp`)

| What | How | Check |
|---|---|---|
| **Echo guard** | Without headphones the mic also hears the speakers, so the other side used to come back a second time as "Me". Every "me" segment is now compared with what the speakers played: the loudness shape in 10 ms steps, at every delay from -0.6 s to +1 s (laptop speakers to Bluetooth). If it matches (correlation ≥ 0.70), the segment is dropped before Whisper. Your voice over theirs doesn't match, so talking over someone is kept. Only the loudness shape of the last 90 s is kept, never audio. On when both sources are on | `th_tests` (echo at 0.97, double-talk 0.12–0.30), `python tests\echo_test.py` |
| **Device reconnect** | Each source re-checks every 2 s which device it should use: your Settings choice if it is plugged in, else the Windows default. Unplug it and listening goes on (silence for that side, with a toast), and it comes back by itself, on the same device or the new default. Plug in a headset or change the default and it switches. The timeline stays in step with the clock, so times and the echo guard stay right | `th_audio_check reconnect` (simulated unplug) |

```powershell
.\build\release\src\tools\th_audio_check.exe reconnect     # both sources, simulated unplug at 4 s: PASS
.\build\release\src\tools\th_audio_check.exe watch 60      # unplug/replug your mic or headset while this runs
.\build\release\src\tools\th_tasks.exe echo THEM.wav ME.wav [--no-guard] --data $env:TEMP\th_echo_data
python tests\echo_test.py                                  # meeting through a simulated room + your voice: 5 checks
```

Done when "the other side isn't transcribed again as Me, and unplugging doesn't stop listening": `tests\echo_test.py` builds a mic track with the meeting coming back through a simulated room (150 ms, reverb, noise), with you talking once over it and once alone. Without the guard, Whisper writes 4 of their sentences as "Me". With it, none, 8 echo segments are dropped before Whisper, and your sentences stay (100% and 80% of the words). `th_audio_check reconnect` brings the mic back in 0.06 s and computer audio in 0.13 s, with both timelines within 0.4 s of the clock. Still for you: unplug your real mic/headset during `th_audio_check watch`, and try a call on speakers.

## Phase 10: finish verification (`installer/firewall_check.ps1`, `th_audio_check speakers`)

Phase 10 runs the checks that the tests can't do alone. Most of them need you: an admin prompt, a cable, your speakers. Version 0.9.1.

| Check | Command | Status |
|---|---|---|
| **8-hour soak** | `python tests\soak.py` (results in `%TEMP%\th_soak\soak\`) | started |
| **Firewall rules** (elevated install) | In a PowerShell opened as administrator: `.\installer\firewall_check.ps1`. If TaskHearing is installed for all users it only checks that install's rules. Otherwise it installs into `%TEMP%\th_fw`, checks the 12 rules, shows that a program at an installed path can't reach the internet while the same program elsewhere can, then uninstalls and checks the rules are gone. Your data folder is not touched | for you |
| **Real unplug** | `.\build\release\src\tools\th_audio_check.exe watch 60`, then unplug and replug the mic or headset, or change the default device | for you |
| **Speakers echo** | `.\build\release\src\tools\th_audio_check.exe speakers`: set the output to speakers (not headphones) first. It plays `tests\data\meeting.wav` out loud for 45 s while the mic listens, and shows each mic segment as `echo` or `kept`. Say something now and then: those should be `kept`. PASS if at least 80% of what the mic heard was caught | for you |
| **Models in the installer** | 0.9.1: `TaskHearing-Setup-0.9.1.exe` + `-1.bin` carry the models and put them next to the program, so they're always there, for every Windows user, and go away with the program. Running Setup again repairs a missing or damaged model and leaves good ones alone. A fresh install with an empty data folder reaches Ready | done |
| Installer update | `.\installer\update_test.ps1`: Setup into a throwaway folder, your data, Update over it (data and models unchanged), Setup again with one model deleted and one damaged (both restored, the 2.5 GB one not copied again), uninstall (models go, data stays) | 25/25 at 0.9.1 |

## 0.9.6: meetings, who is speaking, search, end of day, focus guard, no title bar

- **Meetings are their own thing.** "Start meeting" (top bar, Meetings, Ctrl+Shift+M) collects
  what is said from then on into a meeting with its own transcript, tasks and summary; all-day
  listening keeps going around it. A running meeting shows a red "Meeting 12:04" badge on the top
  bar, on Meetings, on the Now card and on the mini clock. Title, start and end times, people and
  notes can all be edited.
- **Who is speaking.** Click "Them" on any line (Live or a meeting) to name the speaker, for that
  line, the whole run, or the voice. With Settings > People > Remember voices on, the voice model
  (WeSpeaker ResNet34, `models/speaker`) learns each named voice and labels that person by itself
  next time; voices not named yet show as Speaker 1, Speaker 2. Names go into meeting transcripts
  and summaries.
- **Search on Live** (Ctrl+F): every line ever heard, with a "Said by" filter; click a result for
  the lines around it.
- **End of day** (Ctrl+E, the "End of day" button on Today, and by itself at 17:30; Settings
  changes the time or turns it off): tasks added and finished today with the focus time on each,
  meetings, what was heard, unfinished Top 3 with Tomorrow / Drop, and a few sentences by Laya.
- **Say my task out loud** (Focus Time card): Windows' own offline voice says the task and its
  next step every 1–15 minutes of a block.
- **Focus guard** (Settings > Focus guard, off until you turn it on): during a Focus block the
  camera checks 5 times a second whether you are looking at the screen (YuNet + Face Mesh,
  `models/vision`, CPU). Away longer than the grace time (8 s by default): a sound, optionally the
  task spoken, and a "Focus" window with the task and its next step; look back for 5 seconds and it
  closes. "Train it" fits your own looking / away model from 5 dots and a look-away. Pictures are
  never saved; the camera is off outside Focus blocks.
- **No title bar.** The page runs to the top of the window; minimize, maximize and close sit in a
  rounded corner at the top right (`src/app/frameless.cpp`). Windows still treats it as a normal
  window: drag the top to move, double-click to maximize, Snap Layouts on the maximize button,
  resize from every edge.

## 0.9.3 / 0.9.4: your data survives every update; round mini clock, multi-monitor

- **Data safety.** Every key that opens your database is kept twice: `data\keys\` and
  `HKCU\Software\TaskHearing\DatabaseKeys` (both DPAPI-wrapped, so only your Windows login can use
  them). If `taskhearing.key` is lost or replaced, the saved copy that opens the database is put
  back by itself. A new key is never made next to an existing database. The app writes an
  encrypted daily copy to `data\backups\` (7 days kept), and Setup copies the database, its
  `-wal` log and the key to `data\backups\before-<version>-<time>\` before it installs anything.
  Tests set `TH_KEY_REGISTRY=off` so their throwaway keys stay out of the registry.
- **Mini mode** is one round clock, 190 px, on top of every program (0.9.5), drawn like the Focus
  ring on Today, in the SW 340 colours: a thick peach-red ring on the light peach surface, and
  inside it the date (peach red), your time (or the Focus countdown) in big black numbers, the task
  you're on and a second clock in sea green (London by default; Settings > Mini mode second clock).
  While a block runs the ring is the time left (peach red, amber for a break or overtime).
  Point at it for a round play button (start Focus on the current task, or stop); click it for the
  Today popup: Focus 15 / 25 / 45 with Start, +5 min and Stop, and your Top 3 for today (tick
  them off, or press play on one to focus on it). Double-click opens the app.
- **Multi-monitor:** the mini clock, the Now card and the Park-it popup (Ctrl+Shift+D) are always
  placed whole on one monitor (`placeWindow` in `controller.cpp`). A saved spot is used only if
  that monitor is connected now. The mini clock starts in the middle of the main monitor and
  can be locked or re-centred in Settings. Park it pops up on "The monitor I'm working on" (under
  the mouse, default), "My main monitor", or "A spot I choose": drag its green title to set the spot.
- **Study-with-me sound with Focus** (Today page): when on, the soft brown noise starts with each
  Focus block and stops when it ends; "▶ Play now / ■ Stop sound" works by hand any time.
- **Almost-done sounds** for Focus blocks: a soft ting at 1 minute left, then a light tick every
  second for the last 10 (Settings > Focus Time, with a Test button; on by default).
- Dev note: programs started from inside a packaged app (the Claude desktop app is one) have their
  writes to `%LOCALAPPDATA%` redirected to `%LOCALAPPDATA%\Packages\<app>\LocalCache\Local`. A test
  run there made a second `taskhearing.key` that only those programs saw. Run checks against the
  real data folder from a normal shell, or pass `--data` to a throwaway folder.

## 0.9.2: noise, playback, training schedule, tray

- **Live > Fix** now has a note field ("what is this?") and **It's noise, ignore it**: the line and every
  line with the same words (Whisper's "You." in a quiet room) are left out from then on: not shown, not
  cleaned, not used for tasks or training (`noise` table in `src/laya/store.cpp`, checked in
  `Listener::on_segment`). Settings > Noise lists them, with a Remove button.
- **▶ on a Live line** plays what Whisper heard. The sound is kept in memory only, for the last 30 minutes
  of the run (`Listener::line_audio`), never written to disk.
- **Settings > Training > When**: any time you're away, only between two times (can cross midnight), or
  start at a set time each day (within 2 hours of it, once a day). The old "Only at night" switch is
  the window 01:00-06:00. **Keep the computer awake for training** holds off sleep
  (`SetThreadExecutionState`) while a run goes or while it is a training time with enough new examples.
- **Tray**: the tray icon was blank (wrong resource path), so the app seemed to vanish when closed. Fixed;
  opening TaskHearing again shows the running window; **Start with Windows** (`HKCU\...\Run`,
  `TaskHearing --background`) starts it in the tray.
- **Tasks**: a copy button on each task.
- Focus Time: the minutes control is a − [25 min] + pill (hold to repeat, type a number).
- **Mini mode** (header button, tray menu, Ctrl+M): the window hides and a slim bar stays on top of every
  program with only the time (the Focus countdown while a block runs, else the clock) and your task.
  Drag it anywhere; double-click or ⤢ brings the app back.
- **Keep RAM low** (Settings, on by default): every minute, and when the window goes to the tray, the app
  hands pages it touched once (model loading, CUDA start-up, Qt) back to Windows
  (`SetProcessWorkingSetSize`). The models were already all on the GPU; what Task Manager showed (~0.9 GB)
  was that start-up memory. A UI-only run drops from ~170 MB to a few MB; in-use pages come straight back.
- **Google Calendar** (Settings > Google Calendar, `src/gcal`): two-way sync with your primary calendar via
  your own Google Cloud OAuth client (Desktop app). All Google traffic goes through `th_gcal.exe`, which is
  not on the firewall block list; TaskHearing.exe stays blocked. Sync every 10 minutes and 20 s after a
  calendar change; first sync skips events that ended over 30 days ago; changed single instances of a
  repeating Google event are not synced; if both sides changed an event, the change made here wins.
  The refresh token sits in the encrypted database. `th_gcal status|sync|connect|disconnect` by hand.

## Local models and libraries (nothing is downloaded at run time)

| File | What | Size |
|---|---|---|
| `models/audio/silero_vad.onnx` | Silero VAD v5 | 2.2 MB |
| `models/audio/dfn3/*.onnx` | DeepFilterNet3 encoder + 2 decoders | 8.6 MB |
| `models/speaker/wespeaker_en_voxceleb_resnet34_LM.onnx` | WeSpeaker ResNet34-LM voice model (CC BY 4.0; see `models/MODEL-LICENSES.md`) | 26.5 MB |
| `models/vision/face_detection_yunet_2023mar.onnx` | YuNet face detector (MIT) | 0.2 MB |
| `models/vision/face_landmarks.onnx` | Face Mesh V2, 478 landmarks with irises (Apache-2.0) | 4.9 MB |
| `third_party/onnxruntime` | ONNX Runtime 1.24.4 (DirectML build), copied next to each exe | |
| `third_party/directml` | DirectML 1.15.4 | |
| `third_party/engine` | llama.cpp + whisper.cpp + ggml (CUDA) DLLs, built from `third_party/src` | |
| `bakeoff/models/whisper-turbo-q5/` | Whisper large-v3-turbo q5_0 | 547 MB |
| `bakeoff/models/qwen3.5-4b/` | Qwen3.5-4B IQ4_XS (Laya + tasks) | ~2.4 GB |
| `bakeoff/models/qwen3-1.7b/` | Qwen3-1.7B Q5_K_M (Safe profile) | ~1.2 GB |
| `third_party/qt/6.8.3` | Qt 6.8.3 LTS (Quick, Controls, Widgets), copied next to TaskHearing.exe by windeployqt | ~2 GB installed |
