"""The real 4 GB question: load the chosen listener AND the chosen language model together,
run them at the same time, and measure peak VRAM.

  python combined_probe.py --asr whisper-turbo-q5 --llm qwen3-4b-2507
"""
from __future__ import annotations

import argparse
import json
import threading
import time
from pathlib import Path

from asr_bench import BACKENDS
from common import DATA, MODELS, RESULTS, VramSampler, gpu_used_mib, iter_clips, load_catalog
from llm_bench import CLEAN_SCHEMA, CLEAN_SYSTEM, LlamaServer

CAP_MIB = 4096


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--asr", required=True)
    ap.add_argument("--llm", required=True)
    ap.add_argument("--seconds", type=int, default=60)
    a = ap.parse_args()
    cat = load_catalog()
    asr_e = next(e for e in cat["asr"] if e["id"] == a.asr)
    llm_e = next(e for e in cat["llm"] if e["id"] == a.llm)
    gguf = next((MODELS / llm_e["id"]).rglob("*.gguf"))
    wavs = [w for _, w, _ in iter_clips()] or sorted(DATA.rglob("*.wav"))
    if not wavs:
        raise SystemExit("Record at least one clip first.")

    idle = gpu_used_mib()
    with VramSampler(interval_s=0.05) as vs:
        asr = BACKENDS[asr_e["backend"]](asr_e, None)
        llm = LlamaServer(gguf)
        loaded = gpu_used_mib() - vs.baseline
        stop = time.time() + a.seconds
        counts = {"asr": 0, "llm": 0}

        def asr_loop():
            i = 0
            while time.time() < stop:
                asr.transcribe(wavs[i % len(wavs)]); counts["asr"] += 1; i += 1

        def llm_loop():
            while time.time() < stop:
                llm.chat(CLEAN_SYSTEM, "um so like I gotta uh finish that report by friday no cap", CLEAN_SCHEMA,
                         bool(llm_e.get("thinking")))
                counts["llm"] += 1

        threads = [threading.Thread(target=asr_loop), threading.Thread(target=llm_loop)]
        for t in threads: t.start()
        for t in threads: t.join()
        asr.close(); llm.close()

    result = {
        "asr": a.asr, "llm": a.llm, "idle_gpu_used_MiB": idle,
        "loaded_MiB": loaded, "peak_under_load_MiB": vs.delta, "cap_MiB": CAP_MIB,
        "fits_cap": vs.delta <= CAP_MIB,
        "free_left_for_windows_MiB": 6144 - idle - vs.delta,
        "asr_calls": counts["asr"], "llm_calls": counts["llm"],
        "note": "Two processes here = two CUDA contexts (~300 MiB extra). The final single-process app saves that.",
    }
    print(json.dumps(result, indent=2))
    Path(RESULTS / f"combined_{a.asr}__{a.llm}.json").write_text(json.dumps(result, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
