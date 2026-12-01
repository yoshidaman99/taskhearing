"""Language-model bake-off for Laya (cleanup + correct/wrong check) and the task organizer.

  python llm_bench.py --all
  python llm_bench.py --model qwen3-4b-2507

Uses llama.cpp's llama-server on 127.0.0.1 (same runtime as the final C++ app), with the
JSON output forced by a schema, the KV cache in 8-bit and a 4,096-token context.
Results: results/llm_summary.csv and results/llm_out_<model>.jsonl
"""
from __future__ import annotations

import argparse
import csv
import json
import re
import subprocess
import time
from pathlib import Path

from asr_bench import _free_port, _wait_port
from common import DATA, FILLERS, MODELS, RESULTS, TOOLS, VramSampler, load_catalog, load_slang_terms, normalize

from datetime import date

from dates import resolve as resolve_when

TODAY = "2026-11-26 (Thursday)"
TODAY_DATE = date(2026, 11, 26)  # fixed so the answer key in llm_cases.jsonl stays valid

CLEAN_SYSTEM = (
    "You are Laya, a transcript cleaner. Input is one raw speech-to-text line from a casual conversation. "
    "Return the same sentence cleaned: remove filler sounds (um, uh, mm hmm), stutters/repeated words and "
    "non-speech tags like [Music] or *cough*; add punctuation and capitalization; fix obvious "
    "speech-recognition mistakes. KEEP the speaker's slang and wording exactly (gonna, finna, ion, no cap, "
    "lowkey, ain't...). Never make it formal and never add information. "
    "was_correct = true only if the raw line needed no changes besides punctuation/capitalization."
)
CLEAN_SCHEMA = {
    "type": "object",
    "properties": {"clean": {"type": "string"}, "was_correct": {"type": "boolean"}},
    "required": ["clean", "was_correct"],
}

TASK_SYSTEM = (
    f"You extract action items from a conversation. Today is {TODAY}. "
    "Return only real tasks, reminders or appointments someone committed to or asked for; chit-chat and "
    "complaints are not tasks. 'when' = the exact words that say when it is due, copied from the text "
    "(for example 'by Friday', 'the fifth', 'end of the month'); null if no time is said. Do NOT compute "
    "dates. owner is 'me' for the speaker, 'other' if someone else should do it. Titles are short, start "
    "with a verb."
)
TASK_SCHEMA = {
    "type": "object",
    "properties": {"tasks": {"type": "array", "items": {
        "type": "object",
        "properties": {
            "title": {"type": "string"},
            "when": {"type": ["string", "null"]},
            "owner": {"type": "string"},
            "priority": {"type": "string", "enum": ["low", "normal", "high"]},
        },
        "required": ["title", "when", "owner", "priority"],
    }}},
    "required": ["tasks"],
}


class LlamaServer:
    def __init__(self, gguf: Path, ctx: int = 4096):
        exe = next(TOOLS.joinpath("llama.cpp").rglob("llama-server.exe"), None)
        if exe is None:
            raise RuntimeError("llama-server.exe not found - run fetch_models.py --download llama.cpp")
        self.port = _free_port()
        self.log = open(RESULTS / "llama-server.log", "w", encoding="utf-8")
        self.proc = subprocess.Popen(
            [str(exe), "-m", str(Path(gguf).resolve()), "--host", "127.0.0.1", "--port", str(self.port),
             "-ngl", "99", "-c", str(ctx), "-fa", "on", "-ctk", "q8_0", "-ctv", "q8_0",
             "--parallel", "1", "--no-webui"],
            cwd=exe.parent, stdout=subprocess.DEVNULL, stderr=self.log,
        )
        _wait_port(self.port, 180)
        self._wait_ready()

    def _wait_ready(self) -> None:
        import requests

        for _ in range(360):
            try:
                if requests.get(f"http://127.0.0.1:{self.port}/health", timeout=2).status_code == 200:
                    return
            except Exception:
                pass
            time.sleep(0.5)
        raise RuntimeError("llama-server never became ready")

    def chat(self, system: str, user: str, schema: dict, thinking: bool) -> tuple[dict | None, float, float]:
        import requests

        body = {
            "messages": [{"role": "system", "content": system}, {"role": "user", "content": user}],
            "temperature": 0.0, "max_tokens": 400,
            "response_format": {"type": "json_schema", "json_schema": {"name": "out", "schema": schema}},
        }
        if thinking:
            body["chat_template_kwargs"] = {"enable_thinking": False}
        t = time.perf_counter()
        r = requests.post(f"http://127.0.0.1:{self.port}/v1/chat/completions", json=body, timeout=300)
        latency = time.perf_counter() - t
        r.raise_for_status()
        j = r.json()
        tps = float(j.get("timings", {}).get("predicted_per_second", 0.0))
        text = j["choices"][0]["message"]["content"] or ""
        text = re.sub(r"<think>.*?</think>", "", text, flags=re.S).strip()
        try:
            return json.loads(text), latency, tps
        except json.JSONDecodeError:
            return None, latency, tps

    def close(self) -> None:
        self.proc.terminate()
        self.proc.wait(15)
        self.log.close()


def chrf(ref: str, hyp: str, n: int = 6, beta: float = 2.0) -> float:
    """Character n-gram F-score (chrF), 0-100. Self-contained so no extra dependency."""
    from collections import Counter

    r, h = ref.lower(), hyp.lower()
    precs, recs = [], []
    for k in range(1, n + 1):
        rc = Counter(r[i:i + k] for i in range(len(r) - k + 1))
        hc = Counter(h[i:i + k] for i in range(len(h) - k + 1))
        if not rc or not hc:
            continue
        overlap = sum((rc & hc).values())
        precs.append(overlap / sum(hc.values()))
        recs.append(overlap / sum(rc.values()))
    if not precs:
        return 0.0
    p, rc_ = sum(precs) / len(precs), sum(recs) / len(recs)
    return 0.0 if p + rc_ == 0 else 100 * (1 + beta ** 2) * p * rc_ / (beta ** 2 * p + rc_)


def task_match(pred: dict, gold: dict) -> bool:
    text = normalize(pred.get("title", ""))
    return all(normalize(k) in text for k in gold["keywords"])


def run_model(entry: dict) -> dict:
    gguf = next((MODELS / entry["id"]).rglob("*.gguf"), None)
    if gguf is None:
        raise RuntimeError(f"no .gguf in models/{entry['id']}")
    cases = [json.loads(l) for l in (DATA / "llm_cases.jsonl").read_text(encoding="utf-8-sig").splitlines() if l.strip()]
    slang = load_slang_terms()
    think = bool(entry.get("thinking"))

    t0 = time.perf_counter()
    with VramSampler() as vs:
        srv = LlamaServer(gguf)
        load_s = time.perf_counter() - t0
        srv.chat("Reply with JSON.", "hi", CLEAN_SCHEMA, think)  # warm-up
        m = {"json_ok": 0, "calls": 0, "chrf": 0.0, "leftover": 0, "slang_kept": 0, "slang_total": 0,
             "flag_ok": 0, "calc_flag_ok": 0, "tp": 0, "fp": 0, "fn": 0, "due_ok": 0, "due_total": 0, "lat": 0.0, "tps": 0.0}
        out = open(RESULTS / f"llm_out_{entry['id']}.jsonl", "w", encoding="utf-8")
        for c in cases:
            # --- Laya cleanup + correct/wrong flag
            res, lat, tps = srv.chat(CLEAN_SYSTEM, c["raw"], CLEAN_SCHEMA, think)
            m["calls"] += 1; m["lat"] += lat; m["tps"] += tps
            clean = ""
            if res is not None:
                m["json_ok"] += 1
                clean = str(res.get("clean", ""))
                m["chrf"] += chrf(c["clean_ref"], clean)
                words = normalize(clean).split()
                m["leftover"] += any(w in FILLERS for w in words) or bool(re.search(r"\[[^\]]+\]|\*\w+\*", clean))
                m["flag_ok"] += bool(res.get("was_correct")) == (not c["needs_fix"])
                # Computed flag: did the cleanup change any words? Exact by definition.
                changed = normalize(c["raw"]) != normalize(clean)
                m["calc_flag_ok"] += changed == c["needs_fix"]
                nref, nhyp = f" {normalize(c['clean_ref'])} ", f" {normalize(clean)} "
                for term in slang:
                    if f" {term} " in nref:
                        m["slang_total"] += 1
                        m["slang_kept"] += f" {term} " in nhyp
            # --- task extraction from the reference clean text (isolates this step)
            tres, lat2, tps2 = srv.chat(TASK_SYSTEM, c["clean_ref"], TASK_SCHEMA, think)
            m["calls"] += 1; m["lat"] += lat2; m["tps"] += tps2
            preds = (tres or {}).get("tasks", []) if tres is not None else []
            m["json_ok"] += tres is not None
            used = set()
            for g in c["tasks"]:
                hit = next((i for i, p in enumerate(preds) if i not in used and task_match(p, g)), None)
                if hit is None:
                    m["fn"] += 1
                    continue
                used.add(hit)
                m["tp"] += 1
                if g["due"]:
                    m["due_total"] += 1
                    got = resolve_when(preds[hit].get("when"), TODAY_DATE)
                    m["due_ok"] += str(got) == g["due"]
            m["fp"] += len(preds) - len(used)
            out.write(json.dumps({"id": c["id"], "raw": c["raw"], "clean": clean, "flag": (res or {}).get("was_correct"),
                                  "tasks": preds}, ensure_ascii=False) + "\n")
        out.close()
        srv.close()

    n = len(cases)
    prec = m["tp"] / max(m["tp"] + m["fp"], 1)
    rec = m["tp"] / max(m["tp"] + m["fn"], 1)
    return {
        "model": entry["id"],
        "json_valid_%": round(100 * m["json_ok"] / m["calls"], 1),
        "clean_chrF": round(m["chrf"] / n, 1),
        "fillers_left_%": round(100 * m["leftover"] / n, 1),
        "slang_kept_%": round(100 * m["slang_kept"] / max(m["slang_total"], 1), 1),
        "model_flag_acc_%": round(100 * m["flag_ok"] / n, 1),
        "computed_flag_acc_%": round(100 * m["calc_flag_ok"] / n, 1),
        "task_precision_%": round(100 * prec, 1),
        "task_recall_%": round(100 * rec, 1),
        "task_F1_%": round(100 * 2 * prec * rec / max(prec + rec, 1e-9), 1),
        "due_date_acc_%": round(100 * m["due_ok"] / max(m["due_total"], 1), 1),
        "avg_latency_s": round(m["lat"] / m["calls"], 2),
        "tokens_per_s": round(m["tps"] / m["calls"], 1),
        "vram_MiB": vs.delta, "load_s": round(load_s, 1), "gguf": gguf.name,
    }


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--model")
    ap.add_argument("--all", action="store_true")
    a = ap.parse_args()
    entries = [e for e in load_catalog()["llm"] if a.all or e["id"] == a.model]
    rows = []
    for e in entries:
        print(f"== {e['id']}", flush=True)
        try:
            r = run_model(e)
            print("   " + "  ".join(f"{k}={v}" for k, v in r.items() if k not in ("model", "gguf")))
        except Exception as ex:
            r = {"model": e["id"], "note": f"FAILED: {ex}"}
            print(f"   FAILED: {ex}")
        rows.append(r)
    fields = sorted({k for r in rows for k in r}, key=lambda k: (k != "model", k))
    with open(RESULTS / "llm_summary.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        w.writerows(rows)
    print(f"\nSaved {RESULTS / 'llm_summary.csv'}")


if __name__ == "__main__":
    main()
