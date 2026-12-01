# Phase 0 results (2026-11-26)

Tested on this laptop (RTX 3050 6 GB) with your voice: 29 reading clips, 3.4 min, EarPods mic.
Not tested yet: free talk, meeting audio, noisy audio (see "Still to do").

## Decision

| Role | Pick | Backup |
|---|---|---|
| Listener (speech to text) | **Whisper large-v3-turbo q5_0** (whisper.cpp) **with your slang list as a hint** | Parakeet-TDT 0.6B v2 |
| Laya + task organizer | **Qwen3.5-4B IQ4_XS** (llama.cpp), one model, two LoRA adapters | Qwen3-4B-Instruct-2507 IQ4_XS |
| Safe profile (low VRAM) | Qwen3-1.7B Q5_K_M | — |

Plus two pieces of plain code, not AI, because the models were unreliable at these jobs:
- **Dates:** the model copies the date words ("by next Tuesday"); `dates.py` computes the date. 0–33% → 100% correct.
- **Correct/wrong flag:** computed by comparing raw vs cleaned text, not asked of the model.
- **Filler removal:** a word-list pass after the model, because Qwen3.5-4B left um/uh in 20% of lines.

## Listener: your 29 reading clips

| Engine | Fair WER* | Raw WER | Slang right | Speed | VRAM |
|---|---|---|---|---|---|
| **Whisper turbo q5 + slang hint** | **12.1%** | 21.8% | **57%** | 21× realtime | ~0.9–1.0 GB |
| Whisper turbo q8 + slang hint | 13.8% | 23.6% | 50% | 22× | ~1.3–1.4 GB |
| Whisper turbo q5 | 14.7% | 25.8% | 25% | 22× | ~0.9–1.0 GB |
| Whisper turbo q8 | 14.9% | 26.4% | 21% | 22× | ~1.3 GB |
| Parakeet v2 | 15.8% | 23.0% | 21% | 8× | ~0.35–0.55 GB |
| Parakeet v3 | 18.4% | 26.7% | 32% | 8× | ~0.5–0.7 GB |

\* Fair WER ignores formatting ("6am" = "six a.m.", "Lemme" = "Let me"). It still counts places where you
said a line differently from the typed text, so true mishearing is lower than shown.

**Findings**
- The slang hint roughly **doubles slang accuracy** (25% → 57%) at no cost. This is the "instant learning" lever Laya will feed.
- q8 is bigger and no more accurate than q5.
- Parakeet has no hint option and does worse on slang ("lowkey" → "Loki", "deadass" → "That asks", "finna" → "finally").
- Still missed by every engine: **Imma → "Emma"**, **Aight bet → "ain't fit"**, **no cap → "no caps"**, and day names:
  **Tuesday → "year"**, **Wednesday → "website"**. These are what the Whisper LoRA fine-tune (Phase 7) and Laya's corrections memory will target first.

## Laya + tasks: 20 messy slang sample lines

| | Qwen3.5-4B | Qwen3-4B-2507 | Phi-4-mini | Qwen3-1.7B |
|---|---|---|---|---|
| Cleanup quality (chrF, 0–100) | **93.0** | 90.0 | 82.5 | 85.3 |
| Slang kept | 85% | **92%** | 77% ✗ | 100% |
| Leftover fillers/tags | 20% (fixed by code pass) | 0% | 0% | 20% |
| Task F1 | 87.5 | 86.7 | **94.4** | 78.0 |
| Due dates (with dates.py) | 100% | 100% | 100% | 100% |
| Valid JSON | **100%** | 85% | 100% | 100% |
| Avg latency | 1.13 s | 1.98 s | 1.06 s | 0.61 s |
| VRAM | 2.74 GB | 2.75 GB | 2.93 GB | 1.66 GB |

Why Qwen3.5-4B: best cleanup, always valid output, faster than Qwen3-4B. Its weak spots (some fillers
left, slightly less slang kept) are fixed by the filler pass and by Laya training. Phi-4-mini finds tasks
best but rewrites slang, which Laya must never do. With 20 cases one case = 5%, so the two Qwens are
close; Phase 3 will re-check once Laya's LoRA is trained.

## 4 GB check (both models loaded and working at the same time)

| Pair | Peak extra VRAM | Fits 4,096 MB? | Free left for Windows |
|---|---|---|---|
| Whisper q5 + Qwen3.5-4B | 3,524 MB | ✓ | 523 MB |
| Whisper q5 + Qwen3-4B-2507 | 3,554 MB | ✓ | 555 MB |

Measured as two processes (two CUDA contexts). The real app is one process: expect **≈ 3.25 GB**.
Your GPU already uses ~2.0–2.1 GB while idle (Windows, Brave, NVIDIA Broadcast…), so only ~0.5 GB is
left over. Closing NVIDIA Broadcast while TaskHearing runs is recommended; the app's own noise filter replaces it.

## Still to do (optional before Phase 1)

- Record `free` (5 min), `meeting` (10 min) and `noisy` (3 min) to test real conversation, browser audio and noise.
- Re-record line 16 ("Hit me with the link…"): it came out silent. `record.py read` will ask only for that line.
- Fix the reading answer key where you said a line differently (e.g. "the dental appointment", "I'm still gonna").
