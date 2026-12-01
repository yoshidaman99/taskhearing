"""Turn free/meeting/noisy recordings into reference transcripts you correct by hand.

  python make_references.py free            # writes data/free/REVIEW.txt with a draft per clip
  (open REVIEW.txt, fix every line so it is EXACTLY what was said, slang spelled your way)
  python make_references.py free --accept   # turns REVIEW.txt into the .txt reference files

Tips for correcting:
  * Write what was said, not what was meant: "gonna", "ion know", "finna" stay as spoken.
  * Keep um/uh if they were said (the report shows WER with and without fillers).
  * Delete a whole line's text (leave "clip | ") to drop a clip that is unusable.

The draft engine is a different model from the main candidates on purpose, but any draft
can nudge you toward its wording - read each line while listening if you can
(each line lists its .wav file).
"""
from __future__ import annotations

import argparse

from common import DATA, load_catalog

SEP = " | "


def draft(set_name: str, engine: str) -> None:
    from asr_bench import BACKENDS

    folder = DATA / set_name
    wavs = [w for w in sorted(folder.glob("*.wav")) if not w.with_suffix(".txt").exists()]
    if not wavs:
        print("Every clip already has a reference.")
        return
    entry = next(e for e in load_catalog()["asr"] if e["id"] == engine)
    backend = BACKENDS[entry["backend"]](entry, None)
    lines = []
    for i, w in enumerate(wavs, 1):
        print(f"\r  drafting {i}/{len(wavs)}", end="", flush=True)
        lines.append(f"{w.stem}{SEP}{backend.transcribe(w)}")
    backend.close()
    review = folder / "REVIEW.txt"
    review.write_text("# Fix each line to exactly what was said, then run with --accept\n" + "\n".join(lines) + "\n",
                      encoding="utf-8")
    print(f"\nOpen and correct: {review}")


def accept(set_name: str) -> None:
    folder = DATA / set_name
    review = folder / "REVIEW.txt"
    n = dropped = 0
    for line in review.read_text(encoding="utf-8-sig").splitlines():
        if line.startswith("#") or SEP not in line:
            continue
        stem, text = line.split(SEP, 1)
        wav = folder / f"{stem.strip()}.wav"
        if not wav.exists():
            continue
        if text.strip():
            wav.with_suffix(".txt").write_text(text.strip(), encoding="utf-8")
            n += 1
        else:
            wav.unlink()
            dropped += 1
    review.rename(folder / "REVIEW.accepted.txt")
    print(f"Saved {n} references, dropped {dropped} clips.")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("set")
    ap.add_argument("--accept", action="store_true")
    ap.add_argument("--engine", default="parakeet-tdt-0.6b-v2")
    a = ap.parse_args()
    accept(a.set) if a.accept else draft(a.set, a.engine)


if __name__ == "__main__":
    main()
