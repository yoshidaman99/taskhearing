# TaskHearing

**A private AI assistant for Windows that listens to your day, writes down what was said, and turns it into tasks and calendar events. Everything runs on your own PC. Nothing is sent to the internet.**

![The Today screen: Top 3 tasks, a focus timer and today's schedule](docs/phase5/today.png)

TaskHearing hears your microphone ("Me") and your computer's sound ("Them"), such as a video call. It turns speech into text with Whisper, cleans each line with a small local language model called **Laya**, and suggests tasks with due dates. You accept or reject each one. On top of that sit focus tools built for people with ADHD: a Top 3 for the day, a focus timer, a parking lot for stray thoughts and gentle reminders.

> **Status:** version 0.9.6, a working personal project. It is built and tested on one Windows 11 PC with an NVIDIA RTX 3050 (6 GB), with both GPU engines (CUDA and Vulkan). AMD and Intel graphics cards are supported through Vulkan but untested on real AMD or Intel hardware. Expect rough edges on other hardware.

## Download

**[⬇ TaskHearing-Setup-0.9.6-web-auto.exe](https://github.com/yoshidaman99/taskhearing/releases/latest)** (577 MB, Windows 10/11 64-bit, NVIDIA, AMD or Intel GPU)

1. Run the installer. If Windows says "Windows protected your PC", click **More info**, then **Run anyway** (the installer isn't code-signed).
2. Setup looks at your graphics card and installs the right GPU engine. The **Ready to Install** page shows which one:
   - **NVIDIA CUDA** for an NVIDIA RTX or GTX 16-series card with driver 580 or newer.
   - **Vulkan** for everything else: AMD Radeon (RX 400/500 such as the RX 580, and newer), Intel Arc, and older NVIDIA cards.
3. Setup downloads the AI models from Hugging Face (about 3 GB) and checks each one before installing it.
4. Start **TaskHearing** from the Start menu.

Changed your graphics card? Run Setup again and it swaps the engine. To pick one yourself, start Setup from a terminal with `/GPU=cuda` or `/GPU=vulkan`.

Want to build it yourself instead? See [Quick start](#quick-start-build-and-run).

---

## Contents

- [What it does](#what-it-does)
- [Privacy](#privacy)
- [What you need](#what-you-need)
- [Quick start: build and run](#quick-start-build-and-run)
- [How to use it](#how-to-use-it)
- [Brave extension](#brave-extension)
- [Command-line tools](#command-line-tools)
- [Training Laya on your own corrections](#training-laya-on-your-own-corrections)
- [Make an installer](#make-an-installer)
- [Troubleshooting](#troubleshooting)
- [Project layout](#project-layout)
- [How it works](#how-it-works)
- [Tests](#tests)
- [Licenses](#licenses)

---

## What it does

| Feature | What you get |
|---|---|
| **Live transcript** | Every sentence from you ("Me") and from your speakers ("Them"), about 1 second after it is said. |
| **Laya cleanup** | A local AI fixes mishearings and fillers. Fix a line once and Laya gets it right from the next sentence on. |
| **Task Inbox** | Tasks the AI heard ("send the report to Dana by Friday"), with dates. Nothing reaches your list until you **Accept**. |
| **Tasks and Calendar** | Add tasks in plain words ("friday 3pm"), repeating events, alarms with snooze, `.ics` import and export. |
| **Meetings** | **Start meeting** collects the transcript, tasks and a summary for one meeting. |
| **Who is speaking** | Name a voice once and TaskHearing labels that person next time (optional). |
| **Focus tools** | Top 3 today, focus timer with a ring, "Just start 5 min", Break it down into small steps, streaks, study-with-me sound. |
| **Parking lot** | Press **Ctrl+Shift+D** in any app, type a thought, press Enter, and you are back where you were. |
| **End of day** | A short review of what you did, with Tomorrow / Drop for unfinished tasks. |
| **Focus guard** | Optional. The camera checks if you look away during a focus block and nudges you back. Pictures are never saved. |
| **Brave extension** | Your tasks, focus timer and a site blocker in the browser. |
| **Google Calendar sync** | Optional two-way sync using your own Google Cloud OAuth client. |

More screenshots: [Settings](docs/phase5/settings.png) · [Now card](docs/phase5/now_card.png) · [Parking lot](docs/phase5/parking.png) · [Brave popup](docs/phase6/popup.jpg) · [Training](docs/phase7/settings_training.png)

## Privacy

Privacy is the reason this project exists.

- **No cloud AI.** Whisper, Qwen and every other model run on your PC.
- **No network.** The installer adds Windows Firewall rules that block all TaskHearing programs. Training blocks the network itself (`trainer/netguard.py`). The Brave extension talks to the app through Native Messaging, not a network port.
- **Encrypted data.** Your database is encrypted (SQLCipher 4, AES-256). The key is locked to your Windows login with DPAPI.
- **No audio kept.** Sound for the ▶ replay button lives in memory for 30 minutes, then it is gone. Voiceprints are 256 numbers, not sound.
- **The one exception** is Google Calendar sync, which is off until you set it up. It runs in a separate program, `th_gcal.exe`.

Your data lives in `%LOCALAPPDATA%\TaskHearing`. Uninstalling the app leaves it in place.

## What you need

| | Minimum | Tested on |
|---|---|---|
| Windows | Windows 10 64-bit (Windows 11 to capture one app's sound only) | Windows 11 |
| GPU | About 4 GB free video memory, and one of: NVIDIA RTX 20/30/40/50 or GTX 16 with driver 580 or newer (CUDA); AMD Radeon RX 400 series or newer, Intel Arc, or another GPU with a Vulkan 1.2 driver (Vulkan). 4 GB cards such as some RX 580s run the smaller Qwen3-1.7B. | RTX 3050 6 GB, CUDA and Vulkan |
| CPU | AVX2: Intel Core 4th gen (2013) or newer, any AMD Ryzen | Intel Core i5-12450H |
| RAM | 16 GB | 16 GB |
| Disk | About 25 GB to build (Qt, CUDA build, models) | |

Without a GPU you can still use tasks, calendar and focus tools: start the app with `--no-engine`.

**To build from source you also need:**

- [Visual Studio 2022 Build Tools](https://visualstudio.microsoft.com/downloads/) with the **Desktop development with C++** workload (gives MSVC, CMake and Ninja)
- For an NVIDIA GPU: the [CUDA Toolkit](https://developer.nvidia.com/cuda-downloads) (the build script looks for v13.4; edit `third_party/build_engine_deps.ps1` for another version)
- For an AMD or Intel GPU: the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home#windows) (`winget install KhronosGroup.VulkanSDK`)
- Python 3.10 or newer (only for installing Qt, the Python tests and training)
- Git

## Quick start: build and run

The repo itself is small (about 60 MB). The big pieces are not in Git. `setup.ps1` downloads only what the app needs, puts each piece in the right folder, and skips anything you already have. If a download breaks, run it again and it picks up where it stopped.

### 1. Get the code

```powershell
git clone https://github.com/yoshidaman99/taskhearing.git
cd taskhearing
```

### 2. Download everything and build

```powershell
.\setup.ps1 -Build
```

With an AMD or Intel GPU, build the Vulkan engine instead:

```powershell
.\setup.ps1 -Build -Vulkan
```

This takes a while the first time. You should see the tests pass and `Built: ...\build\release\src\app\TaskHearing.exe` at the end (`build\release-vulkan\...` with `-Vulkan`).

| What it downloads | Size | Goes to |
|---|---|---|
| Whisper large-v3-turbo q5_0 (speech to text) | 0.6 GB | `models\whisper-turbo-q5` |
| Qwen3.5-4B IQ4_XS (Laya and the task organizer) | 2.5 GB | `models\qwen3.5-4b` |
| Qwen3-1.7B Q5_K_M (fallback for smaller GPUs) | 1.3 GB | `models\qwen3-1.7b` |
| llama.cpp `b12738` + whisper.cpp `b5907` source | 0.1 GB | `third_party\src` |
| ONNX Runtime 1.24.4 + DirectML 1.15.4 | 0.3 GB | `third_party\onnxruntime`, `third_party\directml` |
| Qt 6.8.3 LTS (the desktop app's UI) | 2 GB | `third_party\qt` |

Then `-Build` compiles the GPU engine once (about 1 hour for CUDA, 15 minutes for Vulkan) and the app. The small audio, voice and face models (40 MB) and SQLite3 Multiple Ciphers are already in the repo.

**Make it lighter:**

| Option | What it skips |
|---|---|
| `-NoSafeModel` | Qwen3-1.7B (1.3 GB). Fine with 6 GB of video memory or more. |
| `-NoQt` | Qt (2 GB). You get the command-line tools and tests, not the desktop app. |
| `-ModelsOnly` | Everything but the three AI models. |

Leave out `-Build` to only download. Build later with `.\third_party\build_engine_deps.ps1`, then `.\build.ps1` (add `-Vulkan` to both for AMD or Intel).

The engine is built to run on other PCs: CUDA code for RTX 20, 30, 40 and 50 cards (or Vulkan shaders for any vendor), and the AVX2 CPU baseline. The app code is the same for both engines: only the DLLs next to the exe differ. It needs CUDA v13.4 to build. To build faster for your card alone, set `CMAKE_CUDA_ARCHITECTURES` in `third_party\engine_deps\CMakeLists.txt` to just your card (for example `86` for RTX 30). For another CUDA version, edit the path in `third_party\build_engine_deps.ps1`.

### 3. Start TaskHearing

```powershell
.\build\release\src\app\TaskHearing.exe
```

The status line shows **Listener ✓ · Laya ✓ · Tasks ✓ · Noise filter ✓ · Ready** after about 10 seconds. Click **Start listening**.

Each part is optional for the build. Without the engine, only the libraries and tools build. Without Qt, everything but `TaskHearing.exe` builds.

## How to use it

### Screens

Switch screens with the left menu or the keyboard.

| Keys | Screen | What it is for |
|---|---|---|
| Ctrl+1 | **Today** | Top 3 tasks, focus timer, parking lot, today's schedule |
| Ctrl+2 | **Live** | The running transcript; fix lines, name speakers, search (Ctrl+F) |
| Ctrl+3 | **Meetings** | Past and running meetings with transcript, tasks and summary |
| Ctrl+4 | **Task Inbox** | Tasks the AI suggests; Accept (A), Edit (E), Reject (R) |
| Ctrl+5 | **Tasks** | All your tasks |
| Ctrl+6 | **Calendar** | Month, day agenda, next 7 days |
| Ctrl+7 | **Settings** | Devices, focus, alerts, Brave, training, people, Google Calendar |

Other shortcuts: **Ctrl+Space** start or stop listening, **Ctrl+Shift+D** park a thought (works in any app), **Ctrl+Shift+M** start a meeting, **Ctrl+E** end of day, **Ctrl+M** mini mode, **Ctrl+L** fix the last line.

### Choose what it listens to

1. Open **Settings**.
2. Under **What the app listens to**, pick your **Microphone (me)** and your **Speaker (them)**. You can also pick one app only, such as `brave.exe`, or turn a side off.
3. Click **Start listening**. Changes apply the next time you start.

### Fix a wrong line

1. On **Live**, click **Fix** next to the line (or press **Ctrl+L** for the last line).
2. Type what was really said and save.

Laya uses the fix from the next sentence on. Fix the same mishearing twice and it is always replaced. If a line is just room noise (Whisper's "You."), choose **It's noise, ignore it**.

### Turn talk into tasks

1. Talk or join a call while listening. About every 2 minutes, and when you stop, suggested tasks appear in **Task Inbox**.
2. Press **Accept**, **Edit** or **Reject** on each one.
3. Accepted tasks with a time go on the calendar with alarms (1 day, 1 hour and 10 minutes before).

### Focus on one task

1. On **Today**, pick up to three tasks for the day.
2. Click **Focus 25 min** or **Just start 5 min**. Click **Break it down** to get small first steps.
3. The ring counts down. A small always-on-top **Now card** shows the task while you work in other apps.

### Run without the AI

```powershell
.\build\release\src\app\TaskHearing.exe --no-engine
```

Tasks, calendar and focus tools open at once and use no GPU.

Other app options: `--data DIR` (use another data folder), `--background` (start in the tray), `--wav FILE --start` (play a file instead of live sound).

## Brave extension

The extension shows your Now task, Top 3, today's calendar and quick add in Brave. During Focus Time it can block distracting sites.

1. In TaskHearing, open **Settings → Brave** and click **Connect Brave**.
2. In Brave, open `brave://extensions` and turn on **Developer mode**.
3. Click **Load unpacked** and pick the `extension\brave` folder.
4. Pin the TaskHearing button, or press **Alt+Shift+T**.

It works in Chrome too. No network port is opened: Brave starts `th_native_host.exe` itself and they talk over stdin and stdout.

## Command-line tools

After building, these are in `build\release\src\tools\` (`th_native_host.exe` is next to the app).

| Tool | What it does | Example |
|---|---|---|
| `th_record` | Record mic and computer sound to WAV segments, noise removed | `th_record --app brave.exe` |
| `th_listen` | Live transcript plus Laya in the console | `th_listen --wav clip.wav` |
| `th_denoise` | Remove noise from one WAV file | `th_denoise in.wav out.wav --bench` |
| `th_laya` | List lines, fix them, teach words, manage rules | `th_laya fix 12 "what I said"` |
| `th_tasks` | Task Inbox, tasks, calendar, `.ics`, Break it down | `th_tasks cal 7` |
| `th_train` | Train, gate, switch or roll back Laya adapters | `th_train run laya` |
| `th_db` | Where the database is and whether it unlocks | `th_db status` |
| `th_gcal` | Google Calendar sync by hand | `th_gcal status` |
| `th_audio_check` | Test device unplug and speaker echo | `th_audio_check reconnect` |
| `th_native_host` | Register the Brave helper | `th_native_host --install` |

Full option lists and measurements are in the [development log](docs/DEVLOG.md).

## Training Laya on your own corrections

TaskHearing never changes the base model. It trains a small add-on (a LoRA adapter, about 40 MB) from your fixes and your Inbox choices.

1. Install training packages in your own Python: `torch` (CUDA), `transformers`, `peft`, `bitsandbytes`, `safetensors`.
2. Download [Qwen/Qwen3.5-4B](https://huggingface.co/Qwen/Qwen3.5-4B) (about 9 GB) into `models\train\Qwen3.5-4B`, then split it so it loads on 16 GB of RAM:

   ```powershell
   hf download Qwen/Qwen3.5-4B --local-dir models\train\Qwen3.5-4B
   ```

   ```powershell
   python trainer\prepare_base.py models\train\Qwen3.5-4B models\train\Qwen3.5-4B-small
   ```

3. In the app, open **Settings → Training** and click **Train now**. Or from the console: `th_train run laya`.

A new adapter goes live only if it scores at least as well as the current one on held-out test cases. You can switch back to any version in **Settings → Training** with **Use this**, with no restart. Training can also run by itself when the PC is idle and plugged in.

## Make an installer

Needs [Inno Setup 6](https://jrsoftware.org/isinfo.php), the CUDA build (`.\build.ps1`) and the Vulkan engine (`.\third_party\build_engine_deps.ps1 -Vulkan`). Every installer carries both engines and installs the one that fits the PC.

```powershell
.\installer\build_installer.ps1 -Web      # dist\TaskHearing-Setup-<ver>-web-auto.exe (577 MB; downloads the models during Setup)
.\installer\build_installer.ps1           # dist\TaskHearing-Setup-<ver>.exe + -1.bin (app + models, 4.8 GB, works offline)
.\installer\build_installer.ps1 -AppOnly  # dist\TaskHearing-Update-<ver>.exe (app only, about 490 MB)
```

The web installer is the one on the Releases page: GitHub allows at most 2 GB per file.

Keep `Setup.exe` and its `-1.bin` file together. Setup installs into Program Files (admin) so it can add the firewall rules. Updates never touch your data folder.

## Troubleshooting

| What you see | What to do |
|---|---|
| `Visual Studio C++ build tools not found.` | Install Visual Studio 2022 Build Tools with the **Desktop development with C++** workload. |
| `GPU engine skipped: run third_party/build_engine_deps.ps1 first` | Run `.\setup.ps1 -Build` (add `-Vulkan` for AMD or Intel). |
| `No GPU found for the AI models` | Update your graphics driver (NVIDIA needs 580 or newer). If you changed graphics cards since installing, run Setup again so it installs the matching engine. |
| `Vulkan SDK not found` when building | `winget install KhronosGroup.VulkanSDK`, then open a new terminal. |
| The first start on an AMD or Intel GPU is slow | Vulkan compiles its shaders on the first run (about a minute). Later starts are fast. |
| `TaskHearing.exe skipped: Qt 6.8 not found in third_party/qt` | Run `.\setup.ps1` without `-NoQt`. |
| `Download failed` or `has the wrong size` | Run `.\setup.ps1` again. It resumes the download. |
| The compiler runs out of heap | `build.ps1` already uses 2 jobs. Close other programs and run it again. |
| The status line never reaches **Ready** | Run `.\setup.ps1 -ModelsOnly` to check the models, then read `%LOCALAPPDATA%\TaskHearing\logs\engine.log`. |
| Not enough GPU memory | The engine picks a profile by itself (Max, Safe with Qwen3-1.7B, or speech only) to stay under 4 GB. Don't use `-NoSafeModel`, so Safe is available. To test one by hand: `th_listen --profile safe`. |
| "Them" lines come back as "Me" when using speakers | The echo guard handles this. Check with `th_audio_check speakers`. Headphones avoid it fully. |
| One-app capture does nothing | It needs Windows 11. Use the whole speaker output on Windows 10. |
| The window closed but the app is still running | It lives in the tray so alarms keep working. Use the tray icon menu to quit. |
| The Brave extension says it cannot reach the app | Click **Connect Brave** again, then run `th_native_host --status`. |
| Training fails at once | Close the app or stop listening first: training needs the whole GPU. **Train now** in the app does this for you. |

## Project layout

```
src/
  audio/      Mic and speaker capture (WASAPI), resampling, speech detection, noise removal, echo guard
  engine/     Whisper + Qwen on one shared ggml (CUDA or Vulkan), GPU scheduler, memory budget
  laya/       Encrypted database, line store, Laya cleanup and correction memory
  tasks/      Task extraction, plain-words dates, repeats, planner, alarms, .ics
  focus/      Top 3, focus sessions, Break it down, streaks, end of day, summaries
  pipeline/   Joins audio → Whisper → Laya → tasks
  notify/     Windows toasts, sounds, spoken reminders
  voice/      Speaker recognition (WeSpeaker)
  vision/     Focus guard (camera, face and gaze)
  bridge/     Native Messaging helper for Brave
  gcal/       Optional Google Calendar sync
  train/      Training data export and the quality gate
  app/        Qt Quick desktop app (QML screens + C++ controllers)
  tools/      Command-line tools
extension/brave/   Browser extension (Manifest V3)
trainer/           Python LoRA training, network guard, seed data
tests/             C++ unit tests, Python integration tests, test audio
installer/         Inno Setup script and installer tests
bakeoff/           Model comparison scripts and results (how the models were chosen)
models/            Small bundled ONNX models (speech detection, noise removal, voice, face)
third_party/       SQLite3MC source and build scripts for the other libraries
docs/              Screenshots and the development log
```

## How it works

```
Mic ("Me") ─┐                                    ┌─> Live transcript
            ├─> 16 kHz ─> Silero VAD ─> DeepFilterNet3 ─> Whisper ─> Laya ─┤
Speakers  ──┘   (echo guard drops "Me" copies of "Them")                   └─> Task organizer ─> Task Inbox ─> Tasks + Calendar + Alarms
("Them")
```

- **Capture:** WASAPI on a real-time thread, a lock-free ring buffer and a polyphase resampler to 16 kHz.
- **Speech detection:** Silero VAD v5 cuts sentences with a short pre-roll and a 25-second cap.
- **Noise removal:** DeepFilterNet3 on the CPU or an Intel iGPU (DirectML).
- **Speech to text:** Whisper large-v3-turbo (q5_0) on CUDA, with the encoder trimmed to the clip length. About 200 ms per sentence.
- **Cleanup and tasks:** Qwen3.5-4B (IQ4_XS) in the same process. Laya adds your 5 most similar past fixes to each prompt. Dates are worked out in C++, not by the model.
- **One GPU, one queue:** speech always goes before text work, and everything stays under a 4 GB video memory budget.

Measured on an RTX 3050: about 1 second from end of speech to cleaned text, 3.9 GB GPU memory at peak, and 87.5 F1 on task extraction. The [development log](docs/DEVLOG.md) has every measurement, and [bakeoff/RESULTS.md](bakeoff/RESULTS.md) explains why these models were picked. The original plan is in [PLAN.md](PLAN.md).

## Tests

```powershell
.\build.ps1            # Release build + all C++ unit tests
.\build.ps1 -Debug     # Debug build with AddressSanitizer
python tests\bridge_test.py .\build\release\src\app\th_native_host.exe $env:TEMP\th_bridge
python tests\echo_test.py           # needs your own recordings (python bakeoff\record.py read)
python tests\netguard_test.py
python tests\soak.py --minutes 15      # leak and speed check; no option = 8 hours
```

Tests use throwaway data folders and set `TH_KEY_REGISTRY=off` so they never touch your real data.

## Licenses

TaskHearing's own code is under the [MIT License](LICENSE).

Bundled and downloaded parts keep their own licenses:

| Part | License |
|---|---|
| Silero VAD | MIT |
| DeepFilterNet3 | MIT / Apache-2.0 |
| WeSpeaker ResNet34-LM voice model | CC BY 4.0 (see [models/MODEL-LICENSES.md](models/MODEL-LICENSES.md)) |
| YuNet face detector | MIT |
| MediaPipe Face Mesh V2 | Apache-2.0 |
| SQLite3 Multiple Ciphers | MIT |
| llama.cpp, whisper.cpp | MIT |
| ONNX Runtime, DirectML | MIT |
| Qt 6 | LGPL-3.0 (linked dynamically) |
| Whisper large-v3-turbo | MIT |
| Qwen3.5-4B, Qwen3-1.7B | Apache-2.0 |
