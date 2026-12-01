"""Speech-to-text bake-off.

  python asr_bench.py --all                    # every ASR model in models.json that is downloaded
  python asr_bench.py --model whisper-turbo-q5 # one model
  python asr_bench.py --all --sets read free   # only some recording sets

Each model runs in its own process so VRAM is measured from a clean baseline.
Results: results/asr_summary.csv and results/asr_hyp_<model>.jsonl (every transcript, for review).
"""
from __future__ import annotations

import argparse
import csv
import json
import socket
import subprocess
import sys
import time
from pathlib import Path

import soundfile as sf

from common import MODELS, RESULTS, TOOLS, VramSampler, canonical, gpu_used_mib, iter_clips, load_catalog, \
    load_slang_terms, normalize, word_errors

# ------------------------------------------------------------------ backends
# Each backend: __init__(entry, prompt) loads the model; transcribe(wav) -> str; close().


class WhisperCppBackend:
    """whisper.cpp server on 127.0.0.1 (the same runtime the C++ app will use)."""

    def __init__(self, entry: dict, prompt: str | None):
        exe = next(TOOLS.joinpath("whisper.cpp").rglob("whisper-server.exe"), None)
        if exe is None:
            raise RuntimeError("whisper-server.exe not found - run fetch_models.py --download whisper.cpp")
        model = MODELS / entry["id"] / entry["file"]
        if not model.exists():
            raise RuntimeError(f"missing {model}")
        self.port = _free_port()
        self.prompt = prompt
        self.proc = subprocess.Popen(
            [str(exe), "-m", str(model), "--host", "127.0.0.1", "--port", str(self.port),
             "-l", "en", "-fa", "-t", "6"],
            cwd=exe.parent, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        _wait_port(self.port, 120)

    def transcribe(self, wav: Path) -> str:
        import requests

        data = {"temperature": "0.0", "response_format": "json"}
        if self.prompt:
            data["prompt"] = self.prompt
        with open(wav, "rb") as f:
            r = requests.post(f"http://127.0.0.1:{self.port}/inference", files={"file": f}, data=data, timeout=300)
        r.raise_for_status()
        return r.json().get("text", "").strip()

    def close(self) -> None:
        self.proc.terminate()
        self.proc.wait(10)


class OnnxAsrBackend:
    def __init__(self, entry: dict, prompt: str | None):
        import onnx_asr
        import onnxruntime as ort

        try:
            ort.preload_dlls()  # CUDA/cuDNN from the nvidia-* pip wheels
        except Exception:
            pass
        providers = [p for p in ("CUDAExecutionProvider", "CPUExecutionProvider") if p in ort.get_available_providers()]
        self.model = onnx_asr.load_model(entry["onnx_asr_name"], quantization=entry.get("quantization"), providers=providers)
        self.note = f"providers={providers}; no prompt support" if prompt else f"providers={providers}"

    def transcribe(self, wav: Path) -> str:
        return str(self.model.recognize(str(wav))).strip()

    def close(self) -> None:
        del self.model


class TransformersBackend:
    """Generic Hugging Face pipeline. Newer models (Qwen3-ASR, Granite Speech) may need their own
    loader; if so this fails loudly and the report says so instead of guessing."""

    def __init__(self, entry: dict, prompt: str | None):
        import torch
        from transformers import pipeline

        path = MODELS / entry["id"]
        self.pipe = pipeline("automatic-speech-recognition", model=str(path), torch_dtype=torch.float16,
                             device="cuda:0", trust_remote_code=True)
        self.note = "prompt ignored" if prompt else ""

    def transcribe(self, wav: Path) -> str:
        audio, sr = sf.read(str(wav), dtype="float32")
        return str(self.pipe({"raw": audio, "sampling_rate": sr})["text"]).strip()

    def close(self) -> None:
        import torch

        del self.pipe
        torch.cuda.empty_cache()


BACKENDS = {"whispercpp": WhisperCppBackend, "onnx_asr": OnnxAsrBackend, "transformers": TransformersBackend}


def _free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def _wait_port(port: int, timeout: float) -> None:
    end = time.time() + timeout
    while time.time() < end:
        with socket.socket() as s:
            if s.connect_ex(("127.0.0.1", port)) == 0:
                return
        time.sleep(0.5)
    raise RuntimeError(f"server on port {port} did not start")


# ------------------------------------------------------------------ run one model

def run_one(model_id: str, sets: list[str] | None, use_prompt: bool) -> dict:
    entry = next(e for e in load_catalog()["asr"] if e["id"] == model_id)
    slang = load_slang_terms()
    prompt = ("Casual talk with slang: " + ", ".join(slang[:60])) if (use_prompt and slang) else None
    label = model_id + ("+prompt" if prompt else "")
    clips = list(iter_clips(sets))
    if not clips:
        raise SystemExit("No clips with reference .txt files in data/. Record some first (see README).")

    baseline = gpu_used_mib()
    t0 = time.perf_counter()
    with VramSampler() as vs:
        backend = BACKENDS[entry["backend"]](entry, prompt)
        load_s = time.perf_counter() - t0
        backend.transcribe(clips[0][1])  # warm-up, not scored

        per_set: dict[str, dict] = {}
        hyp_out = open(RESULTS / f"asr_hyp_{label}.jsonl", "w", encoding="utf-8")
        for set_name, wav, ref in clips:
            dur = sf.info(str(wav)).duration
            t = time.perf_counter()
            hyp = backend.transcribe(wav)
            proc = time.perf_counter() - t
            s = per_set.setdefault(set_name, {"err": 0, "n": 0, "err_nf": 0, "n_nf": 0, "audio": 0.0, "proc": 0.0,
                                              "slang_hit": 0, "slang_total": 0})
            e, n = word_errors(normalize(ref), normalize(hyp))
            e2, n2 = word_errors(normalize(ref, True), normalize(hyp, True))
            e3, n3 = word_errors(canonical(ref), canonical(hyp))
            s["err"] += e; s["n"] += n; s["err_nf"] += e2; s["n_nf"] += n2
            s["err_c"] = s.get("err_c", 0) + e3; s["n_c"] = s.get("n_c", 0) + n3
            s["audio"] += dur; s["proc"] += proc
            nref, nhyp = f" {normalize(ref)} ", f" {normalize(hyp)} "
            for term in slang:
                if f" {term} " in nref:
                    s["slang_total"] += 1
                    s["slang_hit"] += f" {term} " in nhyp
            hyp_out.write(json.dumps({"set": set_name, "clip": wav.name, "ref": ref, "hyp": hyp,
                                      "wer": round(e / max(n, 1), 3)}) + "\n")
        hyp_out.close()
        note = getattr(backend, "note", "")
        backend.close()

    rows = []
    for set_name, s in per_set.items():
        rows.append({
            "model": label, "set": set_name,
            "WER_%": round(100 * s["err"] / max(s["n"], 1), 2),
            "WER_no_fillers_%": round(100 * s["err_nf"] / max(s["n_nf"], 1), 2),
            "fair_WER_%": round(100 * s["err_c"] / max(s["n_c"], 1), 2),
            "slang_recall_%": round(100 * s["slang_hit"] / s["slang_total"], 1) if s["slang_total"] else "",
            "speed_x_realtime": round(s["audio"] / max(s["proc"], 1e-6), 1),
            "vram_MiB": vs.delta, "load_s": round(load_s, 1), "audio_min": round(s["audio"] / 60, 1),
            "baseline_vram_MiB": baseline, "note": note,
        })
    return {"rows": rows}


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--model")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--sets", nargs="*")
    ap.add_argument("--no-prompt-variant", action="store_true", help="skip the '+prompt' (slang hint) runs")
    ap.add_argument("--_child", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--_prompt", action="store_true", help=argparse.SUPPRESS)
    a = ap.parse_args()

    if a._child:  # worker process: run one model, print JSON
        print("@@RESULT@@" + json.dumps(run_one(a.model, a.sets, a._prompt)))
        return

    ids = [e["id"] for e in load_catalog()["asr"]] if a.all else [a.model]
    jobs = []
    for mid in ids:
        jobs.append((mid, False))
        if not a.no_prompt_variant and mid.startswith("whisper"):
            jobs.append((mid, True))  # whisper.cpp supports an initial prompt with your slang words

    all_rows = []
    for mid, use_prompt in jobs:
        print(f"== {mid}{' +prompt' if use_prompt else ''}", flush=True)
        cmd = [sys.executable, __file__, "--_child", "--model", mid] + (["--_prompt"] if use_prompt else [])
        if a.sets:
            cmd += ["--sets", *a.sets]
        p = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8")
        line = next((l for l in p.stdout.splitlines() if l.startswith("@@RESULT@@")), None)
        if line is None:
            err = (p.stderr.strip().splitlines() or ["unknown error"])[-1]
            print(f"   FAILED: {err}")
            all_rows.append({"model": mid, "set": "-", "note": f"FAILED: {err[:200]}"})
            continue
        rows = json.loads(line[len("@@RESULT@@"):])["rows"]
        for r in rows:
            print(f"   {r['set']:8s} WER {r['WER_%']:6.2f}%  fair {r['fair_WER_%']:6.2f}%  slang {r['slang_recall_%']!s:>5}%  "
                  f"{r['speed_x_realtime']:6.1f}x realtime  VRAM +{r['vram_MiB']} MiB")
        all_rows += rows

    out = RESULTS / "asr_summary.csv"
    fields = ["model", "set", "WER_%", "WER_no_fillers_%", "fair_WER_%", "slang_recall_%", "speed_x_realtime", "vram_MiB",
              "load_s", "audio_min", "baseline_vram_MiB", "note"]
    with open(out, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        w.writerows(all_rows)
    print(f"\nSaved {out}")


if __name__ == "__main__":
    main()
