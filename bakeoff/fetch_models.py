"""Check and download bake-off models and runtimes.

  python fetch_models.py --check                 # look up exact files + sizes, download nothing
  python fetch_models.py --download all          # download everything that resolved
  python fetch_models.py --download whisper-turbo-q5 qwen3-4b-2507 llama.cpp

All downloads go into bakeoff/models and bakeoff/tools. Nothing is sent except the
file requests themselves (no account, no token, no personal data).
"""
from __future__ import annotations

import argparse
import json
import shutil
import sys
import urllib.request
import zipfile
from pathlib import Path

from common import MODELS, TOOLS, load_catalog

UA = {"User-Agent": "bakeoff-fetch/1.0"}


def resolve_tool(name: str, spec: dict) -> list[dict]:
    """Newest release that has a file for every pattern. (The 'latest' release of both
    projects is a tag-only release; the Windows builds are in the bNNNN releases.)"""
    req = urllib.request.Request(f"https://api.github.com/repos/{spec['github']}/releases?per_page=15", headers=UA)
    with urllib.request.urlopen(req, timeout=30) as r:
        releases = json.load(r)
    for rel in releases:
        picked = []
        for pattern in spec["asset_patterns"]:
            hit = next((a for a in rel["assets"]
                        if all((p[1:] not in a["name"]) if p.startswith("!") else (p in a["name"]) for p in pattern)),
                       None)
            if hit is None:
                break
            picked.append({"name": hit["name"], "url": hit["browser_download_url"], "mb": hit["size"] / 1e6,
                           "tag": rel["tag_name"]})
        else:
            return picked
    raise RuntimeError(f"no recent release has {spec['asset_patterns']}")


def resolve_hf(entry: dict) -> list[dict]:
    from huggingface_hub import HfApi

    api = HfApi()
    info = api.model_info(entry["hf_repo"], files_metadata=True)
    files = [(s.rfilename, (s.size or 0) / 1e6) for s in (info.siblings or [])]
    if "file" in entry:
        want = [f for f in files if f[0] == entry["file"]]
    elif "file_pattern" in entry:
        want = [f for f in files if f[0].endswith(entry["file_pattern"])]
        want = sorted(want, key=lambda f: f[1])[:1]  # one file, smallest match
    else:  # full transformers snapshot (weights + config + tokenizer)
        want = [f for f in files if not f[0].endswith((".md", ".gitattributes", ".png", ".jpg"))]
    return [{"name": n, "mb": mb} for n, mb in want]


def check(catalog: dict) -> dict:
    plan: dict = {}
    for name, spec in catalog["tools"].items():
        try:
            plan[name] = {"kind": "tool", "files": resolve_tool(name, spec)}
        except Exception as e:
            plan[name] = {"kind": "tool", "error": str(e)}
    for group in ("asr", "llm"):
        for entry in catalog[group]:
            if entry.get("backend") == "onnx_asr":
                plan[entry["id"]] = {"kind": "onnx_asr", "files": [{"name": entry["onnx_asr_name"], "mb": entry["approx_mb"]}]}
                continue
            try:
                files = resolve_hf(entry)
                plan[entry["id"]] = {"kind": group, "files": files} if files else {"kind": group, "error": "no matching file"}
            except Exception as e:
                plan[entry["id"]] = {"kind": group, "error": f"{type(e).__name__}: {e}"}
    return plan


def print_plan(plan: dict) -> None:
    total = 0.0
    for key, item in plan.items():
        if "error" in item:
            print(f"  ✗ {key:24s} NOT FOUND  ({item['error'][:90]})")
            continue
        mb = sum(f["mb"] for f in item["files"])
        total += mb
        names = ", ".join(f["name"] for f in item["files"])[:80]
        print(f"  ✓ {key:24s} {mb:8.0f} MB  {names}")
    print(f"\n  Total if everything is downloaded: {total / 1000:.1f} GB")


def _download(url: str, dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".part")
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=60) as r, open(tmp, "wb") as f:
        shutil.copyfileobj(r, f, length=1 << 20)
    tmp.replace(dest)


def download(catalog: dict, plan: dict, ids: list[str]) -> None:
    from huggingface_hub import hf_hub_download

    entries = {e["id"]: e for g in ("asr", "llm") for e in catalog[g]}
    wanted = [k for k in plan if "all" in ids or k in ids]
    for key in wanted:
        item = plan[key]
        if "error" in item:
            print(f"skip {key}: {item['error']}")
            continue
        print(f"== {key}")
        if item["kind"] == "tool":
            out = TOOLS / key
            for f in item["files"]:
                z = TOOLS / f["name"]
                if not z.exists():
                    _download(f["url"], z)
                with zipfile.ZipFile(z) as zf:
                    zf.extractall(out)
        elif item["kind"] == "onnx_asr":
            import onnx_asr

            e = entries[key]
            onnx_asr.load_model(e["onnx_asr_name"], quantization=e.get("quantization"))  # caches under HF cache
        else:
            e = entries[key]
            if e.get("backend") == "transformers":
                from huggingface_hub import snapshot_download

                snapshot_download(e["hf_repo"], local_dir=MODELS / key,
                                  ignore_patterns=["*.md", "*.png", "*.jpg"])
            else:
                for f in item["files"]:
                    hf_hub_download(e["hf_repo"], f["name"], local_dir=MODELS / key)
        print(f"   done")


def main() -> None:
    # The plan uses ✓ / ✗; a Windows code page (cp1252) can't print them when output is piped.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")  # type: ignore[attr-defined]
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--download", nargs="+", metavar="ID")
    a = ap.parse_args()
    catalog = load_catalog()
    plan = check(catalog)
    print_plan(plan)
    (MODELS / "download_plan.json").write_text(json.dumps(plan, indent=2), encoding="utf-8")
    if a.download:
        download(catalog, plan, a.download)
    elif not a.check:
        ap.print_help()
        sys.exit(1)


if __name__ == "__main__":
    main()
