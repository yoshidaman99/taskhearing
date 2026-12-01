"""Shared helpers for the Phase 0 bake-off: paths, VRAM sampling, text normalization, WER."""
from __future__ import annotations

import json
import re
import subprocess
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent
DATA = ROOT / "data"
MODELS = ROOT / "models"
TOOLS = ROOT / "tools"
RESULTS = ROOT / "results"
SAMPLE_RATE = 16_000

for _d in (DATA, MODELS, TOOLS, RESULTS):
    _d.mkdir(parents=True, exist_ok=True)


def load_catalog() -> dict:
    return json.loads((ROOT / "models.json").read_text(encoding="utf-8-sig"))


# --------------------------------------------------------------------------- VRAM

def gpu_used_mib() -> int:
    """Total used VRAM on GPU 0 in MiB.

    Windows (WDDM) does not report per-process VRAM, so every measurement in this
    kit is a delta of whole-device usage against a baseline taken just before a
    model loads. Close other GPU apps for cleaner numbers.
    """
    try:
        import pynvml  # nvidia-ml-py

        pynvml.nvmlInit()
        h = pynvml.nvmlDeviceGetHandleByIndex(0)
        return int(pynvml.nvmlDeviceGetMemoryInfo(h).used // (1024 * 1024))
    except Exception:
        out = subprocess.run(
            ["nvidia-smi", "--query-gpu=memory.used", "--format=csv,noheader,nounits"],
            capture_output=True, text=True, check=True,
        ).stdout
        return int(out.strip().splitlines()[0])


@dataclass
class VramSampler:
    """Samples device VRAM in a background thread; reports peak over baseline."""

    interval_s: float = 0.1
    baseline: int = 0
    peak: int = 0
    _stop: threading.Event = field(default_factory=threading.Event)
    _thread: threading.Thread | None = None

    def __enter__(self) -> "VramSampler":
        self.baseline = gpu_used_mib()
        self.peak = self.baseline
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()
        return self

    def _run(self) -> None:
        while not self._stop.is_set():
            self.peak = max(self.peak, gpu_used_mib())
            time.sleep(self.interval_s)

    def __exit__(self, *exc) -> None:
        self._stop.set()
        if self._thread:
            self._thread.join()

    @property
    def delta(self) -> int:
        return self.peak - self.baseline


# --------------------------------------------------------------------------- Text

FILLERS = {"um", "uh", "uhm", "umm", "erm", "er", "ah", "hmm", "mm", "mhm"}
_TAG = re.compile(r"[\[\(\*][^\]\)\*]{0,40}[\]\)\*]")  # [Music], (laughs), *cough*
_PUNCT = re.compile(r"[^\w\s']")
_WS = re.compile(r"\s+")


def normalize(text: str, drop_fillers: bool = False) -> str:
    """Lowercase, strip punctuation and non-speech tags. Slang spellings are kept
    as-is on purpose ("gonna" stays "gonna") so slang accuracy is actually measured."""
    t = _TAG.sub(" ", text.lower())
    t = t.replace("’", "'")
    t = _PUNCT.sub(" ", t)
    words = [w.strip("'") for w in t.split()]
    words = [w for w in words if w]
    if drop_fillers:
        words = [w for w in words if w not in FILLERS]
    return _WS.sub(" ", " ".join(words)).strip()


_ONES = "zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen " \
        "seventeen eighteen nineteen".split()
_TENS = "_ _ twenty thirty forty fifty sixty seventy eighty ninety".split()
_ORD = {"one": "first", "two": "second", "three": "third", "five": "fifth", "eight": "eighth", "nine": "ninth",
        "twelve": "twelfth"}


def _num_words(n: int) -> str:
    if n < 20:
        return _ONES[n]
    if n < 100:
        return _TENS[n // 10] + ("" if n % 10 == 0 else " " + _ONES[n % 10])
    return str(n)


def _ordinal(n: int) -> str:
    w = _num_words(n).split()
    last = w[-1]
    w[-1] = _ORD.get(last) or (last[:-1] + "ieth" if last.endswith("y") else last + "th")
    return " ".join(w)


# Spelling variants that mean the same spoken words. Applied to BOTH reference and transcript.
_SAME = {
    "lemme": "let me", "gimme": "give me", "em": "them", "ok": "okay", "na": "nah", "yea": "yeah",
    "rn": "right now", "frontend": "front end", "standup": "stand up", "lowkey": "low key",
    "i'll": "i will", "we're": "we are", "i'm": "i am", "it's": "it is", "that's": "that is",
    "don't": "do not", "you're": "you are", "they're": "they are", "can't": "can not", "won't": "will not",
    "i've": "i have", "let's": "let us", "he'd": "he would", "she'd": "she would", "we'll": "we will",
    "anyways": "anyway", "alright": "all right",
}


def canonical(text: str) -> str:
    """normalize() plus: numbers/times/ordinals as words, a.m./p.m., and common spelling
    variants unified. Used for the fair WER that only counts real mishearing."""
    t = text.lower().replace("’", "'")
    t = re.sub(r"(\d)\s?(a|p)\.?\s?m\b\.?", r"\1 \2m ", t)  # 6am / 6 a.m. -> 6 am
    t = re.sub(r"\b(a|p)\.\s?m\.", r" \1m ", t)              # six a.m. -> six am
    t = re.sub(r"\b(\d{1,2}):(\d{2})\b",
               lambda m: f" {_num_words(int(m.group(1)))} " + ("" if m.group(2) == "00" else
                                                               ("oh " + _ONES[int(m.group(2))] if m.group(2)[0] == "0"
                                                                else _num_words(int(m.group(2))))), t)
    t = re.sub(r"\b(\d{1,2})(st|nd|rd|th)\b", lambda m: " " + _ordinal(int(m.group(1))) + " ", t)
    t = re.sub(r"\b(\d{1,2})\b", lambda m: " " + _num_words(int(m.group(1))) + " ", t)
    t = t.replace("-", " ")
    words = normalize(t).split()
    out = " ".join(_SAME.get(w, w) for w in words)
    return _WS.sub(" ", out).strip()


def word_errors(ref: str, hyp: str) -> tuple[int, int]:
    """Return (edit distance in words, number of reference words)."""
    r, h = ref.split(), hyp.split()
    prev = list(range(len(h) + 1))
    for i, rw in enumerate(r, 1):
        cur = [i] + [0] * len(h)
        for j, hw in enumerate(h, 1):
            cur[j] = min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (rw != hw))
        prev = cur
    return prev[-1], len(r)


def load_slang_terms() -> list[str]:
    p = DATA / "slang_terms.txt"
    if not p.exists():
        return []
    terms = []
    for line in p.read_text(encoding="utf-8-sig").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            terms.append(normalize(line))
    return terms


def iter_clips(sets: list[str] | None = None):
    """Yield (set_name, wav_path, reference_text) for every clip that has a .txt reference."""
    for set_dir in sorted(p for p in DATA.iterdir() if p.is_dir()):
        if sets and set_dir.name not in sets:
            continue
        for wav in sorted(set_dir.glob("*.wav")):
            ref = wav.with_suffix(".txt")
            if ref.exists() and ref.read_text(encoding="utf-8-sig").strip():
                yield set_dir.name, wav, ref.read_text(encoding="utf-8-sig").strip()
