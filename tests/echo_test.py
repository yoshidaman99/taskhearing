"""Phase 9: the speakers' sound is not transcribed a second time as "Me".

    python tests/echo_test.py [th_tasks.exe]

Builds two 16 kHz files in %TEMP%\\th_echo (nothing is kept in the project):
  them.wav  the other side: tests\\data\\meeting.wav, then silence
  me.wav    the microphone without headphones: that meeting coming back through a simulated room
            (150 ms later, reverb, room noise), plus you (bakeoff\\data\\read) talking twice:
            once over the meeting (double-talk) and once alone after it
Runs the real pipeline (VAD -> echo guard -> Whisper) on both, with and without the guard, in a
throwaway data folder. PASS if, with the guard, no "me" line repeats a "them" line, and both of
your sentences are still there; without it the echo does show up (so the test means something).
"""
import os
import re
import subprocess
import sys
import wave

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "release", "src", "tools", "th_tasks.exe")
work = os.path.join(os.environ.get("TEMP", "."), "th_echo")
os.makedirs(work, exist_ok=True)
SR = 16000


def read(path):
    with wave.open(path) as w:
        assert w.getframerate() == SR and w.getnchannels() == 1
        return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float32) / 32768


def write(path, x):
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes((np.clip(x, -1, 1) * 32767).astype(np.int16).tobytes())


def level(x, rms):
    return x * (rms / np.sqrt(np.mean(x ** 2)))


READ = os.path.join(ROOT, "bakeoff", "data", "read")
if not all(os.path.exists(os.path.join(READ, f)) for f in ("read_0002.wav", "read_0003.wav", "read_0002.txt", "read_0003.txt")):
    # Your own recordings (bakeoff/record.py) are not in the public repo.
    print(f"SKIP: needs read_0002 and read_0003 (.wav + .txt) in {READ}. Record them with: python bakeoff\\record.py read")
    sys.exit(0)

meeting = level(read(os.path.join(ROOT, "tests", "data", "meeting.wav")), 0.08)
you1 = level(read(os.path.join(ROOT, "bakeoff", "data", "read", "read_0002.wav")), 0.08)  # over the meeting
you2 = level(read(os.path.join(ROOT, "bakeoff", "data", "read", "read_0003.wav")), 0.08)  # alone, after it
text1 = open(os.path.join(ROOT, "bakeoff", "data", "read", "read_0002.txt"), encoding="utf-8").read()
text2 = open(os.path.join(ROOT, "bakeoff", "data", "read", "read_0003.txt"), encoding="utf-8").read()

total = len(meeting) + SR + len(you2) + SR
them = np.zeros(total, np.float32)
them[:len(meeting)] = meeting

rng = np.random.default_rng(3)
ir = rng.normal(0, 1, 960) * np.exp(-np.arange(960) / 320.0)
ir[0] += 2.0
ir /= np.sqrt(np.sum(ir ** 2))
echo = np.convolve(them, ir)[:total] * 0.5
delay = int(0.150 * SR)
echo = np.concatenate([np.zeros(delay, np.float32), echo[:-delay]])
me = echo + rng.normal(0, 0.002, total).astype(np.float32)
at1 = int(16.0 * SR)  # you talk over the meeting here
me[at1:at1 + len(you1)] += you1
at2 = len(meeting) + SR
me[at2:at2 + len(you2)] += you2
write(os.path.join(work, "them.wav"), them)
write(os.path.join(work, "me.wav"), me)


def words(s):
    return re.findall(r"[a-z0-9']+", s.lower())


def overlap(a, b):
    """Share of a's words that are also in b."""
    wa, wb = words(a), set(words(b))
    return sum(w in wb for w in wa) / max(1, len(wa))


def run(guard):
    data = os.path.join(work, "data-" + ("guard" if guard else "noguard"))
    args = [exe, "echo", os.path.join(work, "them.wav"), os.path.join(work, "me.wav"), "--data", data]
    if not guard:
        args.insert(4, "--no-guard")
    r = subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace")
    lines = {"me": [], "them": []}
    dropped = 0
    for line in r.stdout.splitlines():
        m = re.match(r"\s+(me|them)\s+([\d.]+) s\s+(.*)", line)
        if m:
            lines[m.group(1)].append((float(m.group(2)), m.group(3)))
        elif line.startswith("ECHO_DROPPED"):
            dropped = int(line.split()[1])
    if r.returncode != 0:
        sys.exit("FAIL: th_tasks echo: " + r.stderr[-400:])
    return lines, dropped


def report(lines):
    them_text = " ".join(t for _, t in lines["them"])
    repeats = [(s, t) for s, t in lines["me"] if len(words(t)) >= 3 and overlap(t, them_text) >= 0.6]
    me_text = " ".join(t for _, t in lines["me"])
    return repeats, overlap(text1, me_text), overlap(text2, me_text)


passed = 0


def ok(cond, what):
    global passed
    print(("  ok   " if cond else "  FAIL ") + what)
    if not cond:
        sys.exit(1)
    passed += 1


print("Without the echo guard (how it was before Phase 9):")
lines, _ = run(False)
repeats, _, _ = report(lines)
for s, t in repeats:
    print(f"    me {s:5.1f} s  {t}")
ok(len(repeats) >= 3, f"the speakers' sound comes back as {len(repeats)} \"me\" lines (the problem is real)")

print("With the echo guard:")
lines, dropped = run(True)
for src in ("them", "me"):
    for s, t in lines[src]:
        print(f"    {src:4} {s:5.1f} s  {t}")
repeats, got1, got2 = report(lines)
ok(len(lines["them"]) >= 5, f"the other side is transcribed ({len(lines['them'])} lines)")
ok(not repeats, f"no \"me\" line repeats the other side ({dropped} echo segments dropped before Whisper)")
ok(got1 >= 0.6, f"you talking over them is kept ({got1:.0%} of your words)")
ok(got2 >= 0.6, f"you talking alone is kept ({got2:.0%} of your words)")
print(f"{passed}/{passed} echo checks passed")
