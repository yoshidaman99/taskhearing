"""Soak test (Phase 8): run the real app for hours and check it stays healthy.

    python tests/soak.py                 8 hours (the overnight run)
    python tests/soak.py --minutes 15    a quick check of the harness itself

The app runs with its own data folder (default %TEMP%\\th_soak, so your tasks are untouched) and
plays tests\\data\\meeting.wav again and again in real time through the whole pipeline: Whisper,
Laya, task extraction, the database. Every minute it writes one CSV row: memory, handles, threads,
CPU, GPU memory, and how far the text lagged behind speech. The app's soak log has numbers only
(TH_SOAK_LOG), never what was said.

PASS needs all of these:
  - the app is still running at the end
  - RAM stays under 1.5 GB: the app's own memory in RAM (USS, private working set), not counting
    model files and DLLs, which are mapped from disk and shared (PLAN.md 1). Commit (what Windows
    has promised, incl. CUDA's reservations) is recorded too, for information
  - GPU memory used by the app stays at or under 4 GB
  - 95% of lines arrive within 1.5 s of the end of speech
  - after the warm-up, memory and handles do not keep growing (leak check)
  - text keeps coming: no 5-minute stretch without a transcribed line

Close TaskHearing first: only one copy can run, and the GPU budget is for one copy.
Results: <data>\\soak\\soak-<time>.csv and .txt (the summary is also printed).
"""
import argparse
import csv
import datetime as dt
import os
import statistics
import subprocess
import sys
import time

import psutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ap = argparse.ArgumentParser()
ap.add_argument("--hours", type=float, default=8)
ap.add_argument("--minutes", type=float, help="overrides --hours")
ap.add_argument("--data", default=os.path.join(os.environ.get("TEMP", "."), "th_soak"))
ap.add_argument("--exe", default=os.path.join(ROOT, "build", "release", "src", "app", "TaskHearing.exe"))
ap.add_argument("--wav", default=os.path.join(ROOT, "tests", "data", "meeting.wav"))
ap.add_argument("--interval", type=float, default=60, help="seconds between samples")
a = ap.parse_args()

LIMIT_RAM_MB = 1536
LIMIT_VRAM_MB = 4096
LIMIT_DELAY_S = 1.5
LIMIT_RAM_GROWTH_MB_PER_H = 25   # after warm-up; caches settle, a leak keeps climbing
LIMIT_HANDLE_GROWTH_PER_H = 100
STALL_S = 300

duration_s = (a.minutes * 60) if a.minutes else a.hours * 3600
warmup_s = min(1800, duration_s / 3)  # the models and caches settle first
out_dir = os.path.join(a.data, "soak")
os.makedirs(out_dir, exist_ok=True)
stamp = dt.datetime.now().strftime("%Y%m%d-%H%M")
csv_path = os.path.join(out_dir, f"soak-{stamp}.csv")
txt_path = os.path.join(out_dir, f"soak-{stamp}.txt")
event_log = os.path.join(out_dir, f"events-{stamp}.tsv")


def gpu_used_mb():
    """Total GPU memory in use (MB), or None without nvidia-smi."""
    try:
        r = subprocess.run(["nvidia-smi", "--query-gpu=memory.used", "--format=csv,noheader,nounits"],
                           capture_output=True, text=True, timeout=15)
        return int(r.stdout.split()[0])
    except Exception:
        return None


def gpu_app_mb(pid):
    """GPU memory of this process if the driver reports it (often N/A on Windows desktops)."""
    try:
        r = subprocess.run(["nvidia-smi", "--query-compute-apps=pid,used_memory", "--format=csv,noheader,nounits"],
                           capture_output=True, text=True, timeout=15)
        for line in r.stdout.splitlines():
            p, m = [x.strip() for x in line.split(",")]
            if int(p) == pid and m.isdigit():
                return int(m)
    except Exception:
        pass
    return None


def slope_per_hour(ts, ys):
    """Theil-Sen: the median of all pairwise slopes. One step (Windows trimming the working set,
    a cache filling once) barely moves it; a leak, which climbs all the time, does."""
    s = [(ys[j] - ys[i]) / (ts[j] - ts[i]) for i in range(len(ts)) for j in range(i + 1, len(ts)) if ts[j] > ts[i]]
    return statistics.median(s) * 3600 if s else 0.0


for p in psutil.process_iter(["name"]):
    if (p.info["name"] or "").lower() == "taskhearing.exe":
        sys.exit("TaskHearing is running. Close it (tray icon > Quit) and start the soak test again.")
if not os.path.exists(a.exe):
    sys.exit(f"Build the app first: {a.exe} is missing (.\\build.ps1)")

gpu_base = gpu_used_mb()
env = dict(os.environ, TASKHEARING_DATA=a.data, TH_SOAK_LOG=event_log, QT_FORCE_STDERR_LOGGING="1")
app_log = open(os.path.join(out_dir, f"app-{stamp}.log"), "w", encoding="utf-8", errors="replace")
proc = subprocess.Popen([a.exe, "--data", a.data, "--wav", a.wav, "--loop", "--start"], env=env,
                        stdout=app_log, stderr=subprocess.STDOUT)
ps = psutil.Process(proc.pid)
ps.cpu_percent(None)
print(f"Soak test: {duration_s / 3600:.2f} h, app pid {proc.pid}, GPU in use before start {gpu_base} MB")
print(f"  rows: {csv_path}")

fields = ["minute", "ram_mb", "commit_mb", "working_set_mb", "handles", "threads", "cpu_pct", "vram_app_mb", "gpu_total_mb",
          "lines", "delay_p95_s", "delay_max_s", "tasks_runs", "task_errors"]
rows, events_read = [], 0
t0 = time.time()
last_line_t = t0
alive = True
csv_file = open(csv_path, "w", newline="")
w = csv.DictWriter(csv_file, fieldnames=fields)
w.writeheader()

while time.time() - t0 < duration_s:
    time.sleep(max(1.0, a.interval - ((time.time() - t0) % a.interval)))
    if proc.poll() is not None:
        alive = False
        break
    try:
        mi = ps.memory_full_info()
        r = {"minute": round((time.time() - t0) / 60, 1), "ram_mb": round(mi.uss / 2**20), "commit_mb": round(mi.private / 2**20),
             "working_set_mb": round(mi.rss / 2**20),
             "handles": ps.num_handles(), "threads": ps.num_threads(), "cpu_pct": round(ps.cpu_percent(None) / (psutil.cpu_count() or 1), 1)}
    except psutil.Error:
        alive = False
        break
    total = gpu_used_mb()
    own = gpu_app_mb(proc.pid)
    r["gpu_total_mb"] = total
    r["vram_app_mb"] = own if own is not None else (total - gpu_base if total is not None and gpu_base is not None else None)
    delays, runs, errors = [], 0, 0
    if os.path.exists(event_log):
        with open(event_log, encoding="utf-8") as f:
            lines = f.read().splitlines()
        for line in lines[events_read:]:
            parts = line.split("\t")
            if len(parts) != 3:
                continue
            if parts[1] == "heard":
                delays.append(float(parts[2]))
            elif parts[1] == "tasks":
                runs += 1
            elif parts[1] == "tasks_error":
                errors += 1
        events_read = len(lines)
    if delays:
        last_line_t = time.time()
    delays.sort()
    r.update(lines=len(delays), tasks_runs=runs, task_errors=errors,
             delay_p95_s=round(delays[min(len(delays) - 1, int(0.95 * len(delays)))], 2) if delays else None,
             delay_max_s=round(delays[-1], 2) if delays else None)
    r["_t"] = time.time() - t0
    r["_delays"] = delays
    r["_stalled"] = time.time() - last_line_t > STALL_S and time.time() - t0 > warmup_s / 2
    rows.append(r)
    w.writerow({k: r[k] for k in fields})
    csv_file.flush()
    print(f"  {r['minute']:6.1f} min  RAM {r['ram_mb']} MB  handles {r['handles']}  threads {r['threads']}  CPU {r['cpu_pct']}%"
          f"  VRAM {r['vram_app_mb']} MB  lines {r['lines']}  p95 {r['delay_p95_s']} s", flush=True)

# Stop the app (it is a tray app: no window to close politely), then judge.
if proc.poll() is None:
    for c in ps.children(recursive=True):
        c.kill()
    proc.kill()
    proc.wait(10)
app_log.close()
csv_file.close()

all_delays = sorted(d for r in rows for d in r["_delays"])
after = [r for r in rows if r["_t"] >= warmup_s]
checks = []


def check(name, ok, detail):
    checks.append((ok, name, detail))


check("app still running at the end", alive, "yes" if alive else f"exited early (code {proc.returncode}); see app-{stamp}.log")
peak_ram = max((r["ram_mb"] for r in rows), default=0)
check("RAM under 1.5 GB", bool(rows) and peak_ram < LIMIT_RAM_MB,
      f"peak {peak_ram} MB own memory (commit peak {max((r['commit_mb'] for r in rows), default=0)} MB, for information)")
vr = [r["vram_app_mb"] for r in rows if r["vram_app_mb"] is not None]
check("GPU memory at most 4 GB", bool(vr) and max(vr) <= LIMIT_VRAM_MB, f"peak {max(vr) if vr else 'unknown'} MB")
p95 = all_delays[min(len(all_delays) - 1, int(0.95 * len(all_delays)))] if all_delays else None
check("95% of lines within 1.5 s", p95 is not None and p95 < LIMIT_DELAY_S,
      f"p95 {p95:.2f} s, max {all_delays[-1]:.2f} s over {len(all_delays)} lines" if all_delays else "no lines at all")
ram_slope = slope_per_hour([r["_t"] for r in after], [r["ram_mb"] for r in after])
c_slope = slope_per_hour([r["_t"] for r in after], [r["commit_mb"] for r in after])
h_slope = slope_per_hour([r["_t"] for r in after], [r["handles"] for r in after])
check("no memory growth after warm-up", len(after) >= 3 and ram_slope < LIMIT_RAM_GROWTH_MB_PER_H,
      f"{ram_slope:+.1f} MB/h over {len(after)} samples (limit {LIMIT_RAM_GROWTH_MB_PER_H})")
check("no commit growth after warm-up", len(after) >= 3 and c_slope < LIMIT_RAM_GROWTH_MB_PER_H,
      f"{c_slope:+.1f} MB/h (limit {LIMIT_RAM_GROWTH_MB_PER_H})")
check("no handle growth after warm-up", len(after) >= 3 and h_slope < LIMIT_HANDLE_GROWTH_PER_H,
      f"{h_slope:+.1f} handles/h (limit {LIMIT_HANDLE_GROWTH_PER_H})")
stalls = sum(1 for r in rows if r["_stalled"])
check("text kept coming (no 5-min gap)", stalls == 0, f"{stalls} stalled samples")

passed = all(ok for ok, _, _ in checks)
lines = [f"TaskHearing soak test {stamp}: {len(rows)} samples over {(rows[-1]['_t'] if rows else 0) / 3600:.2f} h "
         f"(warm-up {warmup_s / 60:.0f} min)", ""]
lines += [f"  {'PASS' if ok else 'FAIL'}  {name}: {detail}" for ok, name, detail in checks]
lines += ["", "RESULT: " + ("PASS" if passed else "FAIL"), f"Rows: {csv_path}"]
open(txt_path, "w", encoding="utf-8").write("\n".join(lines) + "\n")
print("\n" + "\n".join(lines))
sys.exit(0 if passed else 1)
