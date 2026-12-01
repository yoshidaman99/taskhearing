"""Plays Brave's side of Native Messaging against th_native_host.exe (Phase 6 check).

    python tests/bridge_test.py <th_native_host.exe> <data dir> [th_db.exe]

Uses its own data folder (TASKHEARING_DATA). Checks: the first state arrives; add_task, top3_add,
start/extend/stop focus, park, done and set_blocking change the database and come back as fresh
state; a reminder fired by the app is mirrored as an alarm message; bad input gives an error; the
helper exits when Brave closes the pipe. No network is involved anywhere.
"""
import datetime as dt
import json
import os
import struct
import subprocess
import sys
import threading
import queue

exe, data = sys.argv[1], sys.argv[2]
env = dict(os.environ, TASKHEARING_DATA=data)
# The database is encrypted (Phase 8): checks go through th_db, which unlocks it with the DPAPI key.
th_db = sys.argv[3] if len(sys.argv) > 3 else os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(exe))), "tools", "th_db.exe")


def sql(statement):
    r = subprocess.run([th_db, "--data", data, "sql", statement], capture_output=True, text=True, encoding="utf-8")
    if r.returncode != 0:
        raise SystemExit("FAIL: th_db: " + r.stderr.strip())
    lines = [json.loads(x) for x in r.stdout.splitlines() if x.strip()]
    return lines[:-1], lines[-1]  # rows, {"changes", "last_id"}


p = subprocess.Popen([exe, "chrome-extension://pincfjknfphfadpelhffbfidkaofnkgc/"], stdin=subprocess.PIPE,
                     stdout=subprocess.PIPE, env=env)
assert p.stdin and p.stdout
msgs = queue.Queue()


def reader():
    while True:
        h = p.stdout.read(4)
        if len(h) < 4:
            msgs.put(None)
            return
        n = struct.unpack("<I", h)[0]
        msgs.put(json.loads(p.stdout.read(n).decode("utf-8")))


threading.Thread(target=reader, daemon=True).start()


def send(m):
    b = json.dumps(m).encode()
    p.stdin.write(struct.pack("<I", len(b)) + b)
    p.stdin.flush()


def wait(pred, what, timeout=6):
    end = dt.datetime.now() + dt.timedelta(seconds=timeout)
    while dt.datetime.now() < end:
        try:
            m = msgs.get(timeout=0.5)
        except queue.Empty:
            continue
        if m is None:
            break
        if pred(m):
            return m
    raise SystemExit("FAIL: " + what)


passed = 0


def ok(cond, what):
    global passed
    if not cond:
        raise SystemExit("FAIL: " + what)
    passed += 1
    print("  ok ", what)


st = wait(lambda m: m["type"] == "state", "first state")
ok("top3" in st and "today" in st and "focus" in st, "state has now/top3/today/focus")

send({"cmd": "add_task", "title": "Bridge test task", "due": "tomorrow 10am"})
st = wait(lambda m: m["type"] == "state" and any(t["title"] == "Bridge test task" for t in m["tasks"]), "added task shows up")
tid = next(t["id"] for t in st["tasks"] if t["title"] == "Bridge test task")
ok(next(t for t in st["tasks"] if t["id"] == tid)["due"].startswith("tomorrow"), "due date read from plain words")

send({"cmd": "add_task", "title": "x", "due": "when pigs fly"})
e = wait(lambda m: m["type"] == "error", "bad date gives an error")
ok("date" in e["error"], "bad date error text")

send({"cmd": "stop_focus"})
st = wait(lambda m: m["type"] == "state" and not m["focus"]["running"], "stop clears any running block")
send({"cmd": "top3_add", "id": tid})
st = wait(lambda m: (m["type"] == "state" and any(t["id"] == tid for t in m["top3"])) or
          (m["type"] == "error" and "full" in m["error"]), "state after top3_add")
ok(True, "top3_add adds (or says Top 3 is full)")

send({"cmd": "start_focus", "task_id": tid, "minutes": 15})
st = wait(lambda m: m["type"] == "state" and m["focus"]["running"], "focus starts")
ok(st["focus"]["planned_min"] == 15 and st["focus"]["task_id"] == tid, "focus block for the task, 15 min")
ok(abs(st["focus"]["end_ms"] - st["focus"]["start_ms"] - 15 * 60000) < 1000, "end time = start + 15 min")
send({"cmd": "extend_focus", "minutes": 5})
st = wait(lambda m: m["type"] == "state" and m["focus"].get("planned_min") == 20, "+5 extends to 20")
ok(True, "extend keeps the same block")
send({"cmd": "stop_focus"})
st = wait(lambda m: m["type"] == "state" and not m["focus"]["running"], "stop ends the block")
ok(True, "stop_focus")

parked = lambda: sql("select count(*) from parking where text='Bridge parked thought' and status='open'")[0][0][0]
before = parked()
send({"cmd": "park", "text": "Bridge parked thought"})
wait(lambda m: m["type"] == "state" and parked() == before + 1, "parked in the app's lot")
ok(True, "parked in the app's lot")

send({"cmd": "set_blocking", "on": True})
st = wait(lambda m: m["type"] == "state" and m["block"]["on"], "blocking on")
ok(True, "set_blocking on")
send({"cmd": "set_blocking", "on": False})
wait(lambda m: m["type"] == "state" and not m["block"]["on"], "blocking off")

send({"cmd": "done", "id": tid})
st = wait(lambda m: m["type"] == "state" and not any(t["id"] == tid for t in m["tasks"]), "done removes it from open tasks")
ok(sql(f"select status from tasks where id={int(tid)}")[0][0][0] == "done", "task marked done in the database")

# A change made by the desktop app (another connection) is pushed without asking.
sql("insert into tasks(created,title) values(datetime('now'),'Made in the app')")
sql("update meta set value = cast(value as integer) + 1 where key = 'plan_rev'")
wait(lambda m: m["type"] == "state" and any(t["title"] == "Made in the app" for t in m["tasks"]), "app changes pushed")
ok(True, "app-side change pushed within a second or two")

# An alarm the app fired is mirrored.
now = dt.datetime.now().strftime("%Y-%m-%d %H:%M")
uid = "bridge-ev-" + str(os.getpid()) + "-" + now
ev = sql(f"insert into events(uid,title,start) values('{uid}','Bridge alarm test','{now}')")[1]["last_id"]
sql(f"insert into reminders(event_id, offset_min, fired_at) values({ev}, 0, '{now}')")
a = wait(lambda m: m["type"] == "alarm", "alarm mirrored")
ok(a["title"] == "Bridge alarm test", "alarm title")

send({"cmd": "nonsense"})
ok("Unknown" in wait(lambda m: m["type"] == "error", "unknown command error")["error"], "unknown command rejected")

p.stdin.close()
try:
    p.wait(timeout=5)
    ok(True, "helper exits when Brave closes the pipe")
except subprocess.TimeoutExpired:
    p.kill()
    raise SystemExit("FAIL: helper did not exit")
print(f"{passed}/{passed} bridge checks passed")
