"""TaskHearing training worker: QLoRA for the "laya" and "tasks" adapters (PLAN.md 4.3).

Started by the app (or th_train) only for a training run, offline, and exits when done. The app
has already freed the GPU. Input is a JSON-lines file of exact prompts and answers, written by
the C++ side with the same chat format the app uses, so training and use always match:

    {"prompt": "<|im_start|>system ... <|im_start|>assistant\n<think>\n\n</think>\n\n",
     "completion": "{\"clean\": \"...\"}", "weight": 1}

Output in --out: PEFT adapter files, adapter.gguf (llama.cpp LoRA, f16) and result.json.
Progress lines on stdout: "PROGRESS <step> <total> <loss>" and "STAGE <text>".

    python train_lora.py --base models/train/Qwen3.5-4B --data train.jsonl --out DIR
                         --llama-cpp third_party/src/llama.cpp [--epochs 3] [--rank 16]
"""
import argparse
import json
import math
import os
import random
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import netguard  # noqa: E402,F401  first: blocks every non-local connection from here on

# Offline, always: nothing in here may reach the network.
os.environ["HF_HUB_OFFLINE"] = "1"
os.environ["TRANSFORMERS_OFFLINE"] = "1"
os.environ["HF_DATASETS_OFFLINE"] = "1"
os.environ.setdefault("PYTORCH_CUDA_ALLOC_CONF", "expandable_segments:True")


def say(*a):
    print(*a, flush=True)


class LazyTensor:
    """One weight in a .safetensors file, read with a plain file read only when the loader asks.

    Replaces safetensors' memory-mapped loader, which crashes on this Windows + Python 3.14 setup
    (access violation in mmap, null-pointer panic in the bytes path). Same small interface the
    transformers loader uses: get_dtype(), get_shape() and t[...].
    """
    DTYPES = {"BF16": "bfloat16", "F16": "float16", "F32": "float32", "I64": "int64", "I32": "int32",
              "U8": "uint8", "I8": "int8", "BOOL": "bool"}

    def __init__(self, path, offset, length, dtype, shape):
        self.path, self.offset, self.length, self.dtype, self.shape = path, offset, length, dtype, shape

    def get_dtype(self):
        return self.dtype

    def get_shape(self):
        return list(self.shape)

    def __getitem__(self, idx):
        import torch
        dt = getattr(torch, self.DTYPES[self.dtype])
        if self.length == 0:
            t = torch.empty(self.shape, dtype=dt)
        else:
            with open(self.path, "rb") as fh:
                fh.seek(self.offset)
                t = torch.frombuffer(bytearray(fh.read(self.length)), dtype=dt).reshape(self.shape)
        return t if idx is Ellipsis else t[idx]


def shrink_vocab_layers(model, torch):
    """Frees ~0.95 GB of GPU memory: the 248k-word embedding table (1.27 GB in bf16, shared with the
    output layer) moves to the CPU, where looking up a few hundred rows is instant, and the output
    layer gets its own 4-bit copy on the GPU (0.33 GB). Neither is trained; only LoRA weights are."""
    import bitsandbytes as bnb

    emb = model.get_input_embeddings()
    w = emb.weight.detach().to("cpu", copy=True)
    vocab, hidden = w.shape

    class CpuEmbedding(torch.nn.Module):
        def __init__(self, weight):
            super().__init__()
            self.weight = torch.nn.Parameter(weight, requires_grad=False)

        def forward(self, ids):
            return torch.nn.functional.embedding(ids.to("cpu"), self.weight).to(ids.device)

    model.config.tie_word_embeddings = False
    if hasattr(model.config, "text_config"):
        model.config.text_config.tie_word_embeddings = False
    model._tied_weights_keys = []
    # Drop the GPU table first: quantizing passes through a full bf16 copy on the GPU.
    model.set_input_embeddings(CpuEmbedding(w))
    model.set_output_embeddings(torch.nn.Identity())
    del emb
    torch.cuda.empty_cache()
    # In 8 pieces: a 4-bit layer unpacks its whole weight to bf16 on every call (1.27 GB at once).
    class ChunkedHead(torch.nn.Module):
        def __init__(self, parts):
            super().__init__()
            self.parts = torch.nn.ModuleList(parts)

        def forward(self, x):
            return torch.cat([p(x) for p in self.parts], dim=-1)

    parts, step = [], (vocab + 7) // 8
    for i in range(0, vocab, step):
        p = bnb.nn.Linear4bit(hidden, min(step, vocab - i), bias=False, compute_dtype=torch.bfloat16, quant_type="nf4")
        p.weight = bnb.nn.Params4bit(w[i:i + step], requires_grad=False, quant_type="nf4")  # w stays as is
        parts.append(p.to(0))  # quantizes on the way to the GPU
    model.set_output_embeddings(ChunkedHead(parts))
    torch.cuda.empty_cache()


class LazyFile:
    """Stands in for safetensors.safe_open in the transformers loader: keys(), get_slice(), exit."""

    def __init__(self, path, *args, **kwargs):
        import struct
        with open(path, "rb") as fh:
            n = struct.unpack("<Q", fh.read(8))[0]
            header = json.loads(fh.read(n))
        self.items = {k: LazyTensor(path, 8 + n + v["data_offsets"][0], v["data_offsets"][1] - v["data_offsets"][0],
                                    v["dtype"], v["shape"]) for k, v in header.items() if k != "__metadata__"}

    def keys(self):
        return list(self.items)

    def get_slice(self, k):
        return self.items[k]

    def get_tensor(self, k):
        return self.items[k][...]

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--llama-cpp", required=True)
    ap.add_argument("--epochs", type=float, default=3)
    ap.add_argument("--rank", type=int, default=16)
    ap.add_argument("--alpha", type=int, default=32)
    ap.add_argument("--lr", type=float, default=2e-4)
    ap.add_argument("--max-len", type=int, default=1024)
    ap.add_argument("--accum", type=int, default=4)
    ap.add_argument("--vram-mb", type=int, default=4096)
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--max-steps", type=int, default=0, help="stop early (tests)")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    t0 = time.time()
    result = {"ok": False}

    try:
        say("STAGE Loading the training copy of the model")
        import torch
        from peft import LoraConfig, get_peft_model
        from transformers import AutoModelForCausalLM, AutoTokenizer, BitsAndBytesConfig

        random.seed(a.seed)
        torch.manual_seed(a.seed)
        if not torch.cuda.is_available():
            raise RuntimeError("no CUDA GPU visible to PyTorch")
        total = torch.cuda.get_device_properties(0).total_memory
        torch.cuda.set_per_process_memory_fraction(min(1.0, a.vram_mb * 1024 * 1024 / total))

        tok = AutoTokenizer.from_pretrained(a.base, local_files_only=True)
        rows = [json.loads(l) for l in open(a.data, encoding="utf-8") if l.strip()]
        if not rows:
            raise RuntimeError("no training examples")
        examples = []
        for r in rows:
            p = tok(r["prompt"], add_special_tokens=False)["input_ids"]
            c = tok(r["completion"] + "<|im_end|>", add_special_tokens=False)["input_ids"]
            ids = (p + c)[: a.max_len]
            labels = ([-100] * len(p) + c)[: a.max_len]
            if any(x != -100 for x in labels):
                for _ in range(max(1, int(r.get("weight", 1)))):  # corrections count more
                    examples.append((ids, labels))
        say(f"STAGE {len(rows)} examples ({len(examples)} with weights)")

        q = BitsAndBytesConfig(load_in_4bit=True, bnb_4bit_quant_type="nf4", bnb_4bit_use_double_quant=True,
                               bnb_4bit_compute_dtype=torch.bfloat16)
        # Text part only: the vision tower is not needed for training and would waste memory.
        import transformers.modeling_utils as mu
        mu.safe_open = LazyFile  # plain-read loader (see LazyTensor)
        model = AutoModelForCausalLM.from_pretrained(a.base, quantization_config=q, dtype=torch.bfloat16,
                                                     device_map={"": 0}, local_files_only=True)
        model.config.use_cache = False
        shrink_vocab_layers(model, torch)
        # Not prepare_model_for_kbit_training: it upcasts the 248k-word embedding to fp32 (+2.4 GB).
        model.gradient_checkpointing_enable(gradient_checkpointing_kwargs={"use_reentrant": False})
        model.enable_input_require_grads()
        cfg = LoraConfig(r=a.rank, lora_alpha=a.alpha, lora_dropout=0.05, bias="none", task_type="CAUSAL_LM",
                         target_modules=["q_proj", "k_proj", "v_proj", "o_proj", "gate_proj", "up_proj", "down_proj"])
        model = get_peft_model(model, cfg)
        if os.environ.get("TH_TRAIN_MEMLOG"):
            say(f"MEM static={torch.cuda.memory_allocated() / 2**20:.0f}MB checkpointing={model.is_gradient_checkpointing}")
        trainable = sum(p.numel() for p in model.parameters() if p.requires_grad)
        say(f"STAGE LoRA rank {a.rank}: {trainable / 1e6:.1f} M trainable values")

        params = [p for p in model.parameters() if p.requires_grad]
        opt = torch.optim.AdamW(params, lr=a.lr, weight_decay=0.0)
        steps_per_epoch = math.ceil(len(examples) / a.accum)
        total_steps = max(1, math.ceil(steps_per_epoch * a.epochs))
        if a.max_steps:
            total_steps = min(total_steps, a.max_steps)
        warm = max(1, total_steps // 20)
        sched = torch.optim.lr_scheduler.LambdaLR(
            opt, lambda s: min(1.0, (s + 1) / warm) * 0.5 * (1 + math.cos(math.pi * min(1.0, s / total_steps))))

        model.train()
        say("STAGE Training")
        step, losses, order = 0, [], []
        while step < total_steps:
            if not order:
                order = list(range(len(examples)))
                random.shuffle(order)
            acc_loss = 0.0
            for _ in range(a.accum):
                if not order:
                    break
                ids, labels = examples[order.pop()]
                x = torch.tensor([ids], device=0)
                y = torch.tensor([labels], device=0)
                # Output layer only for the answer: the prompt comes first and is not learned, and
                # a 248k-word output for every prompt token would cost ~1 GB on a long task prompt.
                first = next(i for i, v in enumerate(labels) if v != -100)
                keep = len(ids) - first + 1
                with torch.autocast("cuda", dtype=torch.bfloat16):
                    logits = model(input_ids=x, logits_to_keep=keep).logits[:, :-1].float()
                    target = y[:, len(ids) - keep + 1:]
                    loss = torch.nn.functional.cross_entropy(logits.reshape(-1, logits.size(-1)), target.reshape(-1),
                                                             ignore_index=-100) / a.accum
                loss.backward()
                acc_loss += loss.item()
                if os.environ.get("TH_TRAIN_MEMLOG"):
                    say(f"MEM len={len(ids)} keep={keep} peak={torch.cuda.max_memory_allocated() / 2**20:.0f}MB")
                    torch.cuda.reset_peak_memory_stats()
            torch.nn.utils.clip_grad_norm_(params, 1.0)
            opt.step()
            sched.step()
            opt.zero_grad(set_to_none=True)
            step += 1
            losses.append(acc_loss)
            say(f"PROGRESS {step} {total_steps} {acc_loss:.4f}")

        say("STAGE Saving")
        peft_dir = os.path.join(a.out, "peft")
        model.save_pretrained(peft_dir)
        peak = torch.cuda.max_memory_allocated() / 1024 / 1024
        del model, opt
        torch.cuda.empty_cache()

        say("STAGE Converting for llama.cpp")
        gguf = os.path.join(a.out, "adapter.gguf")
        guard = os.path.join(os.path.dirname(os.path.abspath(__file__)), "guard_site")  # same no-network guard
        env = dict(os.environ, PYTHONPATH=guard + os.pathsep + os.path.join(a.llama_cpp, "gguf-py") + os.pathsep +
                   os.environ.get("PYTHONPATH", ""))
        conv = subprocess.run([sys.executable, os.path.join(a.llama_cpp, "convert_lora_to_gguf.py"), "--base", a.base,
                               "--outfile", gguf, "--outtype", "f16", peft_dir],
                              env=env, capture_output=True, text=True, encoding="utf-8", errors="replace")
        open(os.path.join(a.out, "convert.log"), "w", encoding="utf-8").write(conv.stdout + "\n" + conv.stderr)
        if conv.returncode != 0 or not os.path.exists(gguf):
            raise RuntimeError("conversion to GGUF failed (see convert.log): " + conv.stderr.strip()[-400:])

        tail = losses[-max(1, len(losses) // 5):]
        result = {"ok": True, "examples": len(rows), "weighted_examples": len(examples), "steps": total_steps,
                  "first_loss": round(losses[0], 4), "final_loss": round(sum(tail) / len(tail), 4),
                  "peak_vram_mb": round(peak), "minutes": round((time.time() - t0) / 60, 2), "rank": a.rank,
                  "epochs": a.epochs}
    except Exception as e:  # reported to the app, never a crash dialog
        result = {"ok": False, "error": f"{type(e).__name__}: {e}", "minutes": round((time.time() - t0) / 60, 2)}
        say("ERROR " + result["error"])
    json.dump(result, open(os.path.join(a.out, "result.json"), "w"), indent=1)
    say("DONE " + json.dumps(result))
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
