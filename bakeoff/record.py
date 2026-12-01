"""Record test audio for the bake-off. Everything stays in bakeoff/data/.

  python record.py read                 # read the sentences in prompts/reading_script.txt (one clip each)
  python record.py free --minutes 5     # just talk the way you normally do
  python record.py meeting --minutes 10 # record computer audio (browser / Zoom / Teams) via WASAPI loopback
  python record.py noisy --minutes 3    # talk with music/TV/keyboard noise on purpose
  python record.py devices              # list mics and speakers

'read' clips get their reference text automatically. For free/meeting/noisy, the
recording is split at pauses into clips of <= 25 s; then run
  python make_references.py <set>
to get a draft transcript per clip that you correct by hand.
"""
from __future__ import annotations

import argparse
import time
from pathlib import Path

import numpy as np
import soundfile as sf

from common import DATA, ROOT, SAMPLE_RATE

MAX_CLIP_S = 25.0
MIN_CLIP_S = 1.0


def _resample(x: np.ndarray, sr_in: int) -> np.ndarray:
    if sr_in == SAMPLE_RATE:
        return x.astype(np.float32)
    from scipy.signal import resample_poly
    from math import gcd

    g = gcd(sr_in, SAMPLE_RATE)
    return resample_poly(x, SAMPLE_RATE // g, sr_in // g).astype(np.float32)


def _mono(x: np.ndarray) -> np.ndarray:
    return x.mean(axis=1) if x.ndim == 2 else x


MIC_NAME: str | None = None  # set from --mic


def pick_mic() -> int:
    """WASAPI input to use. Skips virtual mics (NVIDIA Broadcast) unless asked for by name,
    because they already remove noise and would hide what the models must cope with."""
    import sounddevice as sd

    wasapi = next(i for i, h in enumerate(sd.query_hostapis()) if "WASAPI" in h["name"])
    mics = [(i, d["name"]) for i, d in enumerate(sd.query_devices())
            if d["max_input_channels"] > 0 and d["hostapi"] == wasapi]
    if MIC_NAME:
        hit = next(((i, n) for i, n in mics if MIC_NAME.lower() in n.lower()), None)
        if hit is None:
            raise SystemExit(f"No mic matching '{MIC_NAME}'. Available: {[n for _, n in mics]}")
        return hit[0]
    real = [(i, n) for i, n in mics if "broadcast" not in n.lower() and "webcam" not in n.lower()]
    for pref in ("headset", "realtek"):
        for i, n in real:
            if pref in n.lower():
                return i
    return real[0][0] if real else sd.default.device[0]


def record_mic(seconds: float | None) -> np.ndarray:
    """Record from the chosen mic. seconds=None -> until Enter is pressed."""
    import sounddevice as sd

    dev = pick_mic()
    info = sd.query_devices(dev)
    sr = int(info["default_samplerate"])
    print(f"  mic: {info['name']}")
    chunks: list[np.ndarray] = []

    def cb(indata, frames, t, status):
        chunks.append(indata.copy())

    with sd.InputStream(device=dev, samplerate=sr, channels=1, dtype="float32", callback=cb):
        if seconds is None:
            input()
        else:
            _countdown(seconds)
    return _resample(_mono(np.concatenate(chunks)), sr)


def record_loopback(seconds: float) -> np.ndarray:
    """Record whatever is playing on the default speakers/headphones."""
    import soundcard as scard

    spk = scard.default_speaker()
    mic = scard.get_microphone(spk.name, include_loopback=True)
    sr = 48_000
    parts = []
    with mic.recorder(samplerate=sr, channels=2) as rec:
        end = time.time() + seconds
        try:
            while time.time() < end:
                parts.append(rec.record(numframes=sr // 2))
                left = max(int(end - time.time()), 0)
                print(f"\r  recording computer audio... {left // 60:02d}:{left % 60:02d} left (Ctrl+C to stop early) ",
                      end="", flush=True)
        except KeyboardInterrupt:
            print("\n  stopped early - saving what was recorded")
    print()
    return _resample(_mono(np.concatenate(parts)), sr)


def _countdown(seconds: float) -> None:
    end = time.time() + seconds
    try:
        while (left := end - time.time()) > 0:
            print(f"\r  recording... {int(left) // 60:02d}:{int(left) % 60:02d} left (Ctrl+C to stop early) ", end="", flush=True)
            time.sleep(0.25)
    except KeyboardInterrupt:
        print("\n  stopped early - saving what was recorded")
    print()


def split_on_pauses(x: np.ndarray) -> list[np.ndarray]:
    """Energy-based splitter: cut at the quietest 300 ms near pauses, keep clips <= 25 s."""
    frame = int(0.03 * SAMPLE_RATE)
    n = len(x) // frame
    if n == 0:
        return []
    energy = np.sqrt((x[: n * frame].reshape(n, frame) ** 2).mean(axis=1) + 1e-12)
    thresh = max(np.percentile(energy, 20) * 2.0, 1e-3)
    silent = energy < thresh
    clips, start = [], 0
    max_f, min_f = int(MAX_CLIP_S / 0.03), int(MIN_CLIP_S / 0.03)
    run = 0
    for i in range(n):
        run = run + 1 if silent[i] else 0
        long_enough = i - start >= min_f
        if (run >= 10 and long_enough) or i - start >= max_f:
            cut = i - run // 2 if run >= 10 else start + int(np.argmin(energy[start + max_f // 2: i]) + max_f // 2)
            clips.append((start, cut))
            start = cut
    clips.append((start, n))
    out = []
    for s, e in clips:
        seg = x[s * frame: e * frame]
        # drop clips that are basically silence
        if len(seg) >= MIN_CLIP_S * SAMPLE_RATE and np.sqrt((seg ** 2).mean()) > thresh * 1.2:
            out.append(seg)
    return out


def _next_index(folder: Path) -> int:
    nums = [int(p.stem.split("_")[-1]) for p in folder.glob("*.wav") if p.stem.split("_")[-1].isdigit()]
    return max(nums, default=0) + 1


def save_clips(set_name: str, clips: list[np.ndarray], refs: list[str] | None = None, quiet: bool = False) -> None:
    folder = DATA / set_name
    folder.mkdir(parents=True, exist_ok=True)
    i = _next_index(folder)
    for k, c in enumerate(clips):
        stem = folder / f"{set_name}_{i + k:04d}"
        sf.write(str(stem.with_suffix(".wav")), c, SAMPLE_RATE, subtype="PCM_16")
        if refs:
            stem.with_suffix(".txt").write_text(refs[k], encoding="utf-8")
    if not quiet:
        print(f"Saved {len(clips)} clips to {folder}")


def cmd_read() -> None:
    lines = [l.strip() for l in (ROOT / "prompts" / "reading_script.txt").read_text(encoding="utf-8").splitlines()
             if l.strip() and not l.startswith("#")]
    print("For each line: press Enter, say it the way YOU would say it (change words to your slang if you want,\n"
          "then type what you actually said), press Enter again to stop. Type 's' + Enter to skip a line, 'q' to quit.\n")
    # Lines already recorded in an earlier session are skipped, so you can stop and resume any time.
    progress = DATA / "read_progress.txt"  # original script lines already recorded
    done = set(progress.read_text(encoding="utf-8-sig").splitlines()) if progress.exists() else set()
    saved = 0
    try:
        for n, line in enumerate(lines, 1):
            if line in done:
                continue
            print(f"\n[{n}/{len(lines)}]  {line}")
            cmd = input("  Enter = start, s = skip, q = quit > ").strip().lower()
            if cmd == "q":
                break
            if cmd == "s":
                continue
            print("  ...talk now, press Enter when done")
            audio = record_mic(None)
            if len(audio) < SAMPLE_RATE * 0.5:
                print("  (too short, not saved - try again with this line next time)")
                continue
            changed = input("  If you said it differently, type what you said (or just Enter): ").strip()
            save_clips("read", [audio], [changed or line], quiet=True)  # saved right away
            with open(progress, "a", encoding="utf-8") as f:
                f.write(line + "\n")
            saved += 1
            print(f"  saved ({saved} this session)")
    except (KeyboardInterrupt, EOFError):
        print("\nStopped.")
    print(f"\n{saved} clips saved to {DATA / 'read'}. Run 'record.py read' again any time to continue.")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["read", "free", "meeting", "noisy", "devices"])
    ap.add_argument("--minutes", type=float, default=5)
    ap.add_argument("--mic", help="part of the mic name, e.g. Headset or Realtek (default: a real, non-virtual mic)")
    a = ap.parse_args()
    global MIC_NAME
    MIC_NAME = a.mic
    if a.mode == "devices":
        import sounddevice as sd
        import soundcard as scard

        print(sd.query_devices())
        print("\nDefault speaker (used for meeting loopback):", scard.default_speaker().name)
        return
    if a.mode == "read":
        cmd_read()
        return
    secs = a.minutes * 60
    if a.mode == "meeting":
        print("Play the meeting / video now. Only computer audio is recorded, not your mic.")
    audio = record_loopback(secs) if a.mode == "meeting" else record_mic(secs)
    clips = split_on_pauses(audio)
    save_clips(a.mode, clips)
    print(f"Next: python make_references.py {a.mode}")


if __name__ == "__main__":
    main()
