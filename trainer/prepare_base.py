"""One-time prep of the training copy of the base model: re-split the weights into small files.

Hugging Face ships Qwen3.5-4B as two big files (5.3 + 4.0 GB). On Windows, loading a file reserves
its full size in RAM + page file at once, which fails on a 16 GB laptop with a browser open. Small
pieces (~0.5 GB) are loaded one after another, so training starts with ~1 GB of headroom.

    python prepare_base.py SRC_DIR DST_DIR [--max-mb 512]

Reads with safetensors' read-only mapping (no page-file charge) and copies every other file as is.
"""
import argparse
import json
import os
import shutil

import struct

import torch
from safetensors.torch import save_file

DTYPES = {"BF16": torch.bfloat16, "F16": torch.float16, "F32": torch.float32, "I64": torch.int64,
          "I32": torch.int32, "U8": torch.uint8, "I8": torch.int8, "BOOL": torch.bool}


def read_tensors(path):
    """Yields (name, tensor) with plain reads: no memory mapping, one tensor in memory at a time."""
    with open(path, "rb") as fh:
        n = struct.unpack("<Q", fh.read(8))[0]
        header = json.loads(fh.read(n))
        base = 8 + n
        items = sorted(((k, v) for k, v in header.items() if k != "__metadata__"), key=lambda kv: kv[1]["data_offsets"][0])
        for k, v in items:
            s, e = v["data_offsets"]
            fh.seek(base + s)
            buf = bytearray(fh.read(e - s))
            t = torch.frombuffer(buf, dtype=DTYPES[v["dtype"]]) if e > s else torch.empty(0, dtype=DTYPES[v["dtype"]])
            yield k, t.reshape(v["shape"])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--max-mb", type=int, default=512)
    a = ap.parse_args()
    os.makedirs(a.dst, exist_ok=True)
    index = json.load(open(os.path.join(a.src, "model.safetensors.index.json"), encoding="utf-8"))
    files = sorted(set(index["weight_map"].values()))
    weight_map, shard, size, n = {}, {}, 0, 0
    limit = a.max_mb * 1024 * 1024
    names = []

    def flush():
        nonlocal shard, size, n
        if not shard:
            return
        n += 1
        name = f"model-{n:05d}.safetensors"
        save_file(shard, os.path.join(a.dst, name), metadata={"format": "pt"})
        for k in shard:
            weight_map[k] = name
        names.append(name)
        print(f"wrote {name} ({size / 1e6:.0f} MB, {len(shard)} tensors)", flush=True)
        shard, size = {}, 0

    for f in files:
        for k, t in read_tensors(os.path.join(a.src, f)):
            b = t.numel() * t.element_size()
            if shard and size + b > limit:
                flush()
            shard[k] = t
            size += b
    flush()
    # Final names "model-0000N-of-0000M.safetensors", like the hub layout.
    total = len(names)
    rename = {old: f"model-{i + 1:05d}-of-{total:05d}.safetensors" for i, old in enumerate(names)}
    for old, new in rename.items():
        os.replace(os.path.join(a.dst, old), os.path.join(a.dst, new))
    json.dump({"metadata": index.get("metadata", {}), "weight_map": {k: rename[v] for k, v in weight_map.items()}},
              open(os.path.join(a.dst, "model.safetensors.index.json"), "w", encoding="utf-8"), indent=1)
    for f in os.listdir(a.src):
        p = os.path.join(a.src, f)
        if os.path.isfile(p) and not f.endswith(".safetensors") and f != "model.safetensors.index.json":
            shutil.copy2(p, os.path.join(a.dst, f))
    print(f"done: {total} files in {a.dst}")


if __name__ == "__main__":
    main()
