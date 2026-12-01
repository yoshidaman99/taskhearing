# TaskHearing — Plan

A local Windows app (`TaskHearing.exe`, C++) that listens to your mic and your computer's audio (browser, Zoom/Teams/Meet, anything playing), writes down what was said, cleans it up, checks the sentences, pulls tasks out of it, and puts those tasks on a calendar with reminders, alarms and ADHD-friendly focus tools. It comes with a Brave extension that shows your tasks. Nothing leaves the computer.

Working name: **TaskHearing**. "Laya" in this plan means the **trainable correction layer**: a small add-on to the AI (a LoRA adapter plus a corrections memory) that learns how you talk, fixes sentences, and gets retrained on your corrections. The base AI model (the "root") is never changed.

---

## 1. Your hardware (checked on this laptop)

| Part | What you have | What it means for the app |
|---|---|---|
| Main GPU | **NVIDIA RTX 3050 Laptop, 6 GB VRAM**, compute 8.6 (Ampere), driver 617.42 | Runs the speech AI and the language AI. The app is capped at **4 GB**, which leaves about 2 GB for Windows, Brave and games. |
| Integrated GPU | **Intel UHD Graphics** (shares system RAM, no VRAM of its own) | Good for small, always-on jobs: noise removal, voice detection, speaker detection, and the live "correct or wrong" sentence check. **Not** good for training (too slow, and the training tools don't support it well). |
| CPU | Intel i5-12450H, 8 cores / 12 threads | Audio capture, the database, the UI, translation fallback. |
| RAM | 16 GB | Enough. Target: the app itself uses under 1.5 GB of RAM, not counting model files. |

---

## 2. The AIs: what we need and what I recommend

Your idea was three small AIs. To fit 4 GB and stay accurate, the plan uses **two big ones on the NVIDIA GPU** and **a few tiny helpers on the iGPU/CPU**. The "Laya" and the "task organizer" share one language model with two swappable adapters, which saves about 2.5 GB of VRAM compared with loading two separate models.

### 2.1 Main AIs (NVIDIA GPU, preloaded)

| # | Job | Recommended model | Size on GPU | Why this one | Backup choice |
|---|---|---|---|---|---|
| **AI 1** | **Listener / transcriber** (speech to text, slang-aware, can also translate speech to English) | **Whisper large-v3-turbo**, 5-bit quantized, run with **whisper.cpp** (C++, CUDA) | about 0.8 GB | Near the top for accuracy on casual, messy English; handles accents and slang far better than small models; 809M parameters but fast (4 decoder layers); MIT license; can be fine-tuned on your voice. | **NVIDIA Parakeet-TDT 0.6B v2** (English only, even more accurate on clean English, about 0.7 GB, runs through ONNX). Phase 0 tests both on *your* recordings and keeps the winner. |
| **AI 2** | **Laya: cleanup + sentence checker** (removes "um/uh/like", fixes grammar, marks sentences correct/wrong, keeps your meaning and slang where it matters) | **Qwen3-4B-Instruct-2507**, 4-bit (IQ4_XS / Q4_K_S), run with **llama.cpp** + **LoRA adapter "laya"** | about 2.2 GB (shared with AI 3) | Strongest model in the 3–4B size for following instructions and producing structured output; Apache 2.0 license; llama.cpp can switch LoRA adapters per request at no cost. | **Phi-4-mini (3.8B)** or **Gemma 3 4B**. |
| **AI 3** | **Task organizer** (reads cleaned conversations, pulls out tasks, deadlines, who said what, priorities; also translates text) | **Same Qwen3-4B base** + **LoRA adapter "tasks"** | +0.05 GB (adapter only) | No second model needed. Outputs strict JSON (forced by a grammar), so tasks always parse. | Same as above. |

### 2.2 Helper AIs (iGPU / CPU, tiny)

| Job | Model | Runs on | Size |
|---|---|---|---|
| Noise removal (keyboard, fan, music, background voices, odd noises) **before** transcription | **DeepFilterNet3** (ONNX) | Intel iGPU via OpenVINO (falls back to CPU) | about 10 MB |
| Voice activity detection (only send real speech to the GPU, which stops Whisper from inventing words during silence) | **Silero VAD v5** | CPU | 2 MB |
| Who is speaking (speaker labels in meetings) | **pyannote segmentation 3.0 + 3D-Speaker / WeSpeaker embeddings** (ONNX, via sherpa-onnx) | iGPU / CPU | about 40 MB |
| Live "correct / wrong" flag on each sentence (instant, before the bigger Laya rewrite) | **Laya-Lite**: a small grammar-error classifier (about 100M, DeBERTa-v3-small class), trained on your corrections too | **Intel iGPU** via OpenVINO | about 200 MB of shared RAM |
| Echo cancellation (so the mic doesn't re-record what your speakers play) | **WebRTC Audio Processing** (not an AI model, C++ library) | CPU | small |
| Text translation into other languages (if you need it) | Qwen3-4B for the common languages; **NLLB-200-distilled-600M** with **CTranslate2** (C++, int8) for anything else | NLLB on **CPU**, so VRAM is unaffected | about 600 MB RAM |

### 2.3 VRAM budget (hard cap 4,096 MB)

| Item | Max accuracy profile | Safe profile |
|---|---|---|
| CUDA context (one per process; everything runs in one process) | 300 MB | 300 MB |
| Whisper large-v3-turbo q5 (weights + work buffers) | 800 MB | 800 MB |
| Qwen3-4B IQ4_XS weights | 2,150 MB | — |
| Qwen3-1.7B Q5_K_M weights (Safe profile) | — | 1,250 MB |
| KV cache (2,048–4,096 tokens, 8-bit) | 300 MB | 230 MB |
| LLM work buffers | 250 MB | 200 MB |
| LoRA adapters (laya + tasks) | 60 MB | 40 MB |
| **Total** | **≈ 3,860 MB** | **≈ 2,820 MB** |

How the cap is enforced:
- One process, one CUDA context, one **GPU scheduler thread**. Transcription always has priority; Laya/task jobs run in the gaps. Nothing runs on the GPU in parallel by accident.
- At startup the app reads free VRAM through NVML and `cudaMemGetInfo`. If loading would cross 4,096 MB (or less than 400 MB would be left for Windows), it switches to the Safe profile on its own and tells you.
- All buffers are allocated **once at load** (llama.cpp and whisper.cpp both support fixed sizes). No growth while running, so no slow creep toward the cap.
- A watchdog checks VRAM every 5 s and shows it in the status bar (for example "GPU 3.8 / 4.0 GB").

### 2.4 Preloaded and ready when you press Start

- **When the app opens** (or when Windows starts, if you turn that on), it loads every model into the GPU/iGPU, then runs one **warm-up pass** on each (a 1 s silent clip for Whisper, a 1-token prompt for Qwen) so the CUDA kernels are compiled and cached.
- A splash/status bar shows: `Loading listener ✓ · Laya ✓ · Tasks ✓ · Noise filter ✓ · Ready`.
- **Start** only opens the audio streams. The models are already hot, so the first words show up in about 1 second.
- **Stop** closes the audio streams but **keeps the models loaded**. Only quitting the app (or "Release GPU" in the tray menu, for gaming) frees the VRAM.

---

## 3. How it works (pipeline)

```
 ┌──────────── CAPTURE (CPU, WASAPI) ─────────────┐
 │ Mic  ──────────────►  stream "Me"              │
 │ System audio loopback ─► stream "Them"         │   ← all apps, or chosen apps only
 │ (per-app loopback: Brave, Zoom, Teams…)        │     (Windows 11 process loopback)
 └─────────────────────┬──────────────────────────┘
                       ▼
   Echo cancel (WebRTC) → Noise removal (DeepFilterNet3, iGPU) → VAD (Silero)
                       ▼   speech segments only
   ┌──────── GPU scheduler (NVIDIA, ≤ 4 GB) ────────┐
   │ AI 1  Whisper turbo  → raw transcript + times  │
   │ AI 2  Qwen3-4B + LoRA "laya"  → clean sentence │
   │ AI 3  Qwen3-4B + LoRA "tasks" → task JSON      │
   └─────────────────────┬──────────────────────────┘
                         ▼
   Laya-Lite (iGPU) flags ✓/✗ live     Speaker labels (iGPU/CPU)
                         ▼
   Encrypted local database (SQLite + SQLCipher)
      ├─ Transcripts (raw + clean, both kept)
      ├─ Task Inbox (AI suggestions waiting for YOUR approval)
      ├─ Tasks / Calendar / Alarms / Focus sessions
      └─ Laya training queue
                         ▼
   Qt 6 desktop UI  ·  Windows toast alarms  ·  Brave extension (Native Messaging, no network)
```

Details:
1. **Two streams = free "Me / Them" labels.** Mic is you, loopback is everyone else. In-person meetings use speaker detection on the mic.
2. **Per-app capture.** On Windows 11 the app can record *only* Brave, *only* Zoom, and so on (`AUDIOCLIENT_PROCESS_LOOPBACK`), so music in Spotify doesn't end up in your notes.
3. **Raw text is never thrown away.** You always see both the clean version and what was actually heard. Laya training needs the raw text.
4. **Cleanup before tasks.** Whisper's output goes through Laya first; the task organizer only sees clean text. Odd noises are handled in three places: the noise filter removes them from the audio, VAD drops non-speech, and Laya removes tags like `[Music]`, `*cough*` and repeated filler.
5. **Task extraction** runs every ~2 minutes during a conversation and once more at the end with the whole conversation, so tasks that build up over a meeting are caught.

---

## 4. Laya: training, safety and "never forget my fixes"

### 4.1 What gets learned
- **Every sentence** goes into the Laya queue: raw text, cleaned text, and your accept/edit. **The app never waits for training**; transcription and task work keep running.
- **"Send to Laya" button** on every sentence (and the hotkey `Ctrl+L`): mark it wrong, type or pick the correct version, optionally add a note ("'bet' means 'okay' here"). These examples weigh 10× more than auto-accepted ones.
- Slang/vocabulary list: words and names you add (or that Laya learns) are also passed to Whisper as hints, so the **listener** improves too, not just the cleanup.

### 4.2 Two-speed learning (so a mistake doesn't come back)
| Speed | How | When it takes effect |
|---|---|---|
| **Instant** | A **corrections memory**: each fix is stored, and the 5 most similar past fixes are added to Laya's prompt next time (retrieval with a small embedding model on CPU), plus an exact-phrase replacement list. | **Next sentence.** No training needed. |
| **Durable** | **LoRA retraining** of the "laya" adapter (and "tasks" adapter from your task edits) on all collected examples. | After the next training run (nightly, when idle, or when you press "Train now"). |
| **Listener** (optional) | LoRA fine-tune of Whisper on your saved voice clips + corrected text, so it hears your slang, accent and the noises you want ignored. | Monthly or on demand; merged and converted back to whisper.cpp format. |

### 4.3 How training fits in 4 GB
- Training is **never** run at the same time as listening. When you start a training run (or it starts by itself when idle and plugged in), the app pauses, unloads the inference copies, trains, then reloads everything (≈ 30 s).
- **QLoRA** (4-bit base, rank 16, sequence 512, batch 1, gradient checkpointing) on Qwen3-4B needs about 3.5 GB, inside the cap. A run on a few thousand sentences takes about 10–30 minutes on the 3050.
- The iGPU is **not** used for heavy training (Intel UHD is too slow and PyTorch support for it is poor). It **does** train and run Laya-Lite, the small classifier, in the background, which is the part you asked to run on the integrated GPU.
- Training runs in a separate bundled **offline Python worker** (PyTorch + PEFT/Unsloth). C++ has no reliable training tools for this. The worker has no network access, is started only for training, and exits when done. Everything you use day to day is C++.

### 4.4 Protecting the Laya and the root across updates
- **Two folders, kept apart:**
  - `C:\Program Files\TaskHearing\`: the program. Updates replace only this.
  - `%LOCALAPPDATA%\TaskHearing\`: **your** data. Updates never write here.
    - `models\base\`: base models, **read-only**, each with a SHA-256 hash (the "root").
    - `adapters\laya\v001, v002…` and `adapters\tasks\…`: every trained version is kept.
    - `memory\corrections.db`, `data\taskhearing.db` (encrypted).
- Each adapter records the hash of the base model it was trained on. If an update ever brings a new base model, **the old base and your adapter stay active** until you choose to move, and then Laya retrains on the new base from your saved examples. Nothing is lost.
- **Quality gate:** a new adapter is only switched on if it does at least as well as the previous one on (a) a held-out test set and (b) **every correction you ever sent**. If it fails, it is rejected and the old one stays.
- **One-click rollback** to any earlier Laya version.
- To stop it from forgetting old lessons, each training run mixes in all past corrections (replay), not just new ones.

---

## 5. Tasks, calendar, alarms, focus (ADHD-friendly design)

### 5.1 You stay in charge of your tasks
- AI-found tasks land in a **Task Inbox** as *suggestions*. Nothing goes on your list or calendar until you **Accept / Edit / Reject** (one key each: `A` / `E` / `R`).
- You can lock tasks ("don't let AI change this") and set your own rules ("anything from Monday standup is low priority").
- Each task links back to the exact moment in the conversation, with audio playback if you keep audio.

### 5.2 Calendar and alarms
- Day / week / month views, drag to schedule, recurring events, all-day items.
- **Import/export `.ics` files** (works with Google/Outlook calendars by file, no account login, no sync, no network).
- Alarms with Windows toast notifications + sound, snooze options (5 / 15 / 60 min / "tonight" / "tomorrow"), and **alarms that keep reminding you until you acknowledge them** (optional).
- Reminders at points you pick (for example 1 day, 1 hour and 10 minutes before).

### 5.3 What the research says works for ADHD, and how the app uses it
These are based on well-established ADHD sources: Russell Barkley's "point of performance" principle (put reminders where and when the action happens), the Safren CBT program for adult ADHD (planning, breaking tasks down, managing distraction), and common clinical advice on time blindness. Phase 0 includes a short review to confirm details before building.

| ADHD challenge | What the research suggests | Feature in TaskHearing |
|---|---|---|
| Out of sight, out of mind | Externalize: reminders at the point of performance | Always-on-top **"Now" card** with the one current task; Brave extension badge with today's count; toasts. |
| Big tasks feel impossible | Break into concrete next steps | **"Break it down"** button: Laya splits a task into 5–15-minute steps; you edit them. |
| Time blindness | Make time visible; check how long things really take | **Visual countdown ring**, time estimate vs actual tracking, "you usually take 2× your estimate" hint. |
| Getting started | Implementation intentions ("When X, I will Y"); small first step | Each task can have a **"first 2 minutes"** step; a "Just start 5 minutes" button. |
| Focus sessions | Short, flexible work blocks with real breaks (Pomodoro-style, but adjustable) | **Focus Time**: 15/25/45/custom minutes, break timer, optional "flow mode" that doesn't interrupt you while you're on a roll and reminds you to take a break after 90 min (to manage hyperfocus). |
| Distraction | Write the distraction down and come back to it later (Safren's "distractibility delay") | **Distraction parking lot**: hotkey `Ctrl+Shift+D` saves a thought in 2 s without leaving focus. |
| Websites pull you away | Reduce triggers in the environment | During Focus Time, the **Brave extension can block sites you list** (on/off by you). |
| Transitions | Warnings before switching | **Transition alerts** 10 and 2 minutes before the next event. |
| Too many choices | Limit the daily list | **"Top 3 today"** view; the rest is hidden until you ask. |
| Motivation | Immediate small rewards, no shame | Completion sound/animation, streaks that **don't reset to zero harshly** (a missed day is a pause, not a failure). |
| Working alone is hard | Body doubling | Optional "study with me" ambient mode (timer + quiet ambient sound), all local. |

---

## 6. Brave extension

- **Manifest V3** extension, loaded with "Load unpacked" in `brave://extensions` (no Web Store needed).
- Talks to the app through **Native Messaging**: Brave starts a tiny helper program and they talk through stdin/stdout. **No network port is opened**, not even on localhost.
- Popup shows: Now task, Top 3, today's calendar, Inbox count, Start Focus button, quick-add task.
- Badge with tasks due today; Brave notifications for reminders (mirrors the desktop alarms).
- Optional site blocker during Focus Time (declarativeNetRequest).
- Optional: "Capture this tab's meeting" button that tells the desktop app to record only Brave's audio.

---

## 7. Privacy: closed off from the internet

- **No network code** in the app at all: no telemetry, no update checks, no cloud AI.
- The installer adds a **Windows Firewall rule that blocks outbound traffic** for `TaskHearing.exe` and the training worker. Even a bug couldn't send data.
- Models are downloaded **once** during setup (or copied from a USB drive), hash-checked, and from then on everything works offline. Updates are an installer file you run yourself.
- Database encrypted with SQLCipher; key protected by Windows DPAPI (tied to your Windows login).
- You choose whether to keep audio (off by default: text only), and set auto-delete periods.
- **Recording consent:** in many places it is illegal to record a call without the other people's consent. The app shows a reminder when it starts recording a meeting, and can optionally paste a "this meeting is being transcribed" note for you.

---

## 8. Technology stack (C++)

| Part | Choice | Why |
|---|---|---|
| Language / build | **C++20**, CMake, vcpkg, MSVC 2022 | What you asked for; mature on Windows. |
| UI | **Qt 6 (QML)** | Good calendar/list widgets, system tray, smooth UI, low memory. (Alternative: Dear ImGui, lighter but more work for a calendar.) |
| Speech AI | **whisper.cpp** (ggml, CUDA) | C++, fast, fixed memory. |
| Language AI | **llama.cpp** (ggml, CUDA), with runtime LoRA switching and JSON grammars | C++, shares the same ggml backend as whisper.cpp. |
| iGPU helpers | **ONNX Runtime + OpenVINO execution provider** (falls back to DirectML/CPU) | Runs on Intel UHD. |
| Diarization / VAD | **sherpa-onnx** (C++) | Ready-made pipeline. |
| Translation | **CTranslate2** (C++) + NLLB-200-600M | C++, int8, CPU. |
| Audio | **WASAPI** (mic + loopback + per-process loopback), **WebRTC APM** for echo cancellation | Native Windows, low latency. |
| Storage | SQLite + SQLCipher | One encrypted file. |
| Notifications | Windows toast notifications (WinRT) | Native look, works when minimized. |
| Training worker | Embedded Python 3.12 + PyTorch (CUDA) + PEFT/Unsloth, offline | Only realistic option for LoRA training. |
| Installer | WiX or Inno Setup | Firewall rule, Native Messaging registration, data-folder setup. |

**Not wasting memory:**
- RAII everywhere, no raw `new/delete`, smart pointers only where ownership is shared.
- Audio goes through **fixed-size lock-free ring buffers** allocated once; no memory allocation in the audio thread.
- Models are memory-mapped from disk (no second copy in RAM).
- Debug builds run with AddressSanitizer + the MSVC CRT leak checker; CI fails on any leak.
- Targets: **app RAM < 1.5 GB**, **VRAM ≤ 4.0 GB**, **CPU < 15 %** while listening, **delay from speech to text < 1.5 s**.

---

## 9. Project layout

```
AI Task and Hearing/
├─ CMakeLists.txt, vcpkg.json
├─ src/
│  ├─ app/          main.cpp, tray, startup preload, settings
│  ├─ audio/        wasapi_capture, process_loopback, ring_buffer, aec, resampler
│  ├─ ai/           gpu_scheduler, vram_budget, asr_whisper, llm_qwen, lora_manager,
│  │                denoise_dfn, vad_silero, diarization, laya_lite, translator
│  ├─ laya/         corrections_memory, training_queue, adapter_registry, quality_gate
│  ├─ tasks/        extractor, inbox, task_model, rules
│  ├─ calendar/     events, recurrence, ics_import_export, alarms, reminders
│  ├─ focus/        focus_session, timers, distraction_lot, stats
│  ├─ storage/      db (SQLCipher), migrations, dpapi_key
│  ├─ bridge/       native_messaging_host (separate small exe)
│  └─ ui/           QML views: Live, Inbox, Tasks, Calendar, Focus, Laya, Settings
├─ trainer/         offline Python worker (laya_lora.py, tasks_lora.py, whisper_lora.py, laya_lite.py)
├─ extension/brave/ manifest.json, popup, service worker, blocker rules
├─ models/          (not in git) download + hash manifest
├─ tests/           unit, audio fixtures, WER benchmark, VRAM/leak tests
└─ installer/
```

---

## 10. Build phases

| Phase | What gets built | Done when |
|---|---|---|
| **0. Model bake-off** (≈ 3–4 days) | Record 20–30 minutes of **you talking normally** + a browser meeting + noisy clips. Measure Whisper-turbo vs Parakeet vs distil-whisper on word error rate, slang accuracy, speed and VRAM. Test Qwen3-4B vs Phi-4-mini vs Gemma-3-4B on cleanup + task extraction. Check for newer small models released since mid-2026. | A short report with the winners and measured VRAM. |
| **1. Audio core** (1 wk) | WASAPI mic + loopback + per-app loopback, echo cancellation, noise removal, VAD, saving segments. | Clean speech segments from Brave and the mic, labeled Me/Them. |
| **2. GPU engine** (1 wk) | One process with whisper.cpp + llama.cpp sharing CUDA, GPU scheduler, VRAM budget + watchdog, preload + warm-up. | Live transcript in the console, ≤ 4 GB measured, < 1.5 s delay. |
| **3. Laya v1** (1 wk) | Cleanup prompt + LoRA slot, raw/clean storage, "Send to Laya", corrections memory (instant fixes). Laya-Lite moved to Phase 7 (decided 2026-11-26: it needs PyTorch and your corrections). | A corrected mistake doesn't repeat on the next similar sentence. |
| **4. Tasks + UI** (2 wks) | Qt UI: Live view, Task Inbox, Tasks, Calendar, alarms, reminders, toasts, .ics import/export. | Meeting → suggested tasks → accepted → on calendar with alarm. (Done 2026-11-26: Qt 6.8 Quick app in `src/app`; `th_tasks e2e` passes.) |
| **5. Focus / ADHD tools** (1 wk) ✓ | Now card, Top 3, Focus Time, break-down, parking lot, transition alerts, time estimates. Plus: choose the mic and speaker in Settings. | Usable day-to-day. **Built and tested** (focus store 40/40, screenshots in `docs/phase5/`); day-to-day use is yours to judge. |
| **6. Brave extension** (4–5 days) ✓ | MV3 extension + native messaging host + site blocker. | Tasks visible and updated in Brave with no network port. **Built** (`extension/brave`, `th_native_host`; protocol test 15/15); loading it in your Brave is the last check. |
| **7. Training** (1.5 wks) ✓ | Offline trainer for laya/tasks LoRA (QLoRA ≤ 4 GB), quality gate, versions, rollback, idle scheduling; Whisper LoRA; Laya-Lite training on iGPU. Whisper LoRA and Laya-Lite are deferred until there are real recordings and corrections (decided 2026-11-26). | Train → gate → hot-swap with no restart; rollback works. **Built** (`trainer/`, `src/train`, `th_train`, Settings → Training). Seed-set runs: Laya 15 min, held-out word accuracy 94.5 → 95.9; tasks 5 min, F1 87.5 → 93.8. Peak VRAM about 2.8 GB. In-app check (`TaskHearing --train-selftest`): train → gate → live swap → rollback, all in one running app. |
| **8. Hardening + installer** (1 wk) ✓ | Firewall rule, DPAPI/SQLCipher, leak tests, 8-hour soak test, installer that keeps the data folder across updates. | Update installs without touching Laya or the base models. **Built** (`installer/`, `src/laya/db.cpp`, `trainer/netguard.py`, `tests/soak.py`). `installer\update_test.ps1` 21/21: after an update all 32 data files (database, key, adapters, models) are byte-for-byte the same. 15-min soak: own RAM 0.86 GB, GPU 3.95 GB, p95 delay 0.70 s, no growth. ASan: 229 core checks clean. The 8-hour soak run is still to do (you start it). |
| **9. Audio leftovers** (added after the plan) ✓ | Echo guard: with speakers and no headphones, the other side's voice reaching the mic is not transcribed again as Me. Device reconnect: unplugging, swapping or changing the default mic or output device doesn't stop listening. | **Built** (`src/audio/echo_guard.cpp`, `src/audio/live_source.cpp`). `tests/echo_test.py` 5/5 through the real pipeline: 4 repeated Me lines without the guard, none with it, your own words kept (100% while talking over them, 80% alone). `th_audio_check reconnect` PASS (back in 0.06 s / 0.13 s). A physical unplug test and a speakers test are still to do (you). |
| **10. Finish verification** (added after the plan) | Run the checks that need real hardware or admin: 8-hour soak, firewall rules of an elevated install, a physical unplug, echo with real speakers. | All four pass. **Tools built** (`installer/firewall_check.ps1`, `th_audio_check speakers`). Version 0.9.0, `update_test.ps1` 21/21. Soak started; the firewall, unplug and speakers runs are for you (README, Phase 10). |

Roughly **8–10 weeks** of focused work for the whole thing. A usable first version (phases 0–4: listen → clean → tasks → calendar) in about 4–5 weeks.

---

## 11. Risks and honest limits

- **4 GB is tight for the "max accuracy" profile** (≈ 3.86 GB). If Brave/Windows are using a lot of VRAM at the time, the app switches to the Safe profile (Qwen3-1.7B), which is a little weaker at task extraction.
- **Training can't happen while listening** on this GPU; it runs when idle/overnight. Instant fixes come from the corrections memory in the meantime.
- **The iGPU is weak.** It can run the small helpers and train Laya-Lite, but not the big models.
- **Very heavy slang / mumbling**: Whisper is good but not perfect. Real gains come after a few hundred of your own corrections plus the Whisper fine-tune.
- **Mic picking up speaker audio** is handled with echo cancellation, but headphones give much better "Me/Them" separation.
- Model choices reflect what was known as of mid-2026; Phase 0 re-checks for anything newer and better before building.

---

## 12. Questions for you before building

1. **"Translator": which languages?** Do you mean (a) speech → clean English text, or (b) translating into or from another language (which one)?
2. Did I read **"Laya"** right as the trainable correction layer (LoRA adapter)?
3. Which meeting apps do you use (Zoom, Teams, Google Meet in Brave, Discord)?
4. Keep the audio recordings, or text only?
5. Do you usually use **headphones** or **laptop speakers** during calls?
