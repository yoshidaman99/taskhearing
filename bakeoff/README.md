# Phase 0: model bake-off

Goal: pick the listener (speech to text) and the language model (Laya + tasks) using
**your own voice and slang**, measured on this laptop's RTX 3050 with the 4 GB cap.

All commands run from this folder with the bake-off Python:

```powershell
.\.venv\Scripts\python.exe <script>.py ...
```

## Steps

| # | What | Command | Time |
|---|---|---|---|
| 1 | Install packages (one time) | `.\setup.ps1` | ~5 min |
| 2 | Download runtimes + models (one time) | `python fetch_models.py --download all` | depends on internet |
| 3 | Read the script in your own words (31 lines) | `python record.py read` | ~10 min |
| 4 | Talk freely, like you do with friends | `python record.py free --minutes 5` | 5 min |
| 5 | Record a meeting / YouTube / call from the browser | `python record.py meeting --minutes 10` | 10 min |
| 6 | Talk with noise on purpose (music, TV, typing) | `python record.py noisy --minutes 3` | 3 min |
| 7 | Get draft text for 4–6, then fix it by hand | `python make_references.py free` → edit `data\free\REVIEW.txt` → `python make_references.py free --accept` (same for `meeting`, `noisy`) | ~20–30 min |
| 8 | Add your own slang to `data\slang_terms.txt` | (edit the file) | 2 min |
| 9 | Speech-to-text bake-off | `python asr_bench.py --all` | ~20 min |
| 10 | Language-model bake-off | `python llm_bench.py --all` | ~10 min |
| 11 | Both winners loaded together under the 4 GB cap | `python combined_probe.py --asr <winner> --llm <winner>` | 1 min |

Close NVIDIA Broadcast, games and video before steps 9–11. Every VRAM number is a
whole-GPU delta (Windows can't report per-app VRAM), so other GPU apps add noise.

## What gets measured

**Listener** (`results/asr_summary.csv`, per recording set)
- `WER_%`: word error rate; lower is better. Slang spelled as spoken counts.
- `WER_no_fillers_%`: the same, ignoring um/uh.
- `slang_recall_%`: how often your slang words came out right.
- `speed_x_realtime`: 20 means 1 minute of audio is done in 3 seconds.
- `vram_MiB`: extra GPU memory while running.
- `+prompt` rows: Whisper given your slang list as a hint. This is the "instant learning" lever.

**Language model** (`results/llm_summary.csv`, on `data/llm_cases.jsonl`)
- `clean_chrF`: how close the cleanup is to the correct cleanup (0–100).
- `fillers_left_%`: cleanups that still contain um/uh or [Music]-style tags.
- `slang_kept_%`: slang that survived cleanup. Laya must not "fix" your slang.
- `correct_wrong_acc_%`: did it flag a sentence as needing a fix correctly.
- `task_precision/recall/F1_%`, `due_date_acc_%`: did it find the right tasks and dates.
- `json_valid_%`, `avg_latency_s`, `tokens_per_s`, `vram_MiB`.

## Candidates (see `models.json`)

| Listener | Runtime in the final C++ app |
|---|---|
| Whisper large-v3-turbo q5_0 / q8_0 | whisper.cpp |
| Parakeet-TDT 0.6B v2 / v3 (int8) | ONNX Runtime / sherpa-onnx |
| Qwen3-ASR-0.6B *(optional)* | no confirmed C++ runtime yet |
| Granite 4.0 1B Speech *(optional)* | no confirmed C++ runtime yet |

| Language model | File |
|---|---|
| Qwen3-4B-Instruct-2507 | IQ4_XS, 2.27 GB |
| Qwen3.5-4B | IQ4_XS, 2.48 GB |
| Phi-4-mini-instruct | Q4_K_M, 2.49 GB |
| Qwen3-1.7B (Safe profile) | Q5_K_M, 1.26 GB |

Excluded: Gemma 4 E4B (smallest file 4.7 GB, over the cap on its own).

## Privacy

Recordings, transcripts and results stay in `data/` and `results/`. The only network use is the
one-time downloads in steps 1–2. The test servers listen on 127.0.0.1 only.
