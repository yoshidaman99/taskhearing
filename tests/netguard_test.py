"""Phase 8: the training worker cannot reach the network (trainer/netguard.py).

    python tests/netguard_test.py

Checks, in a child Python each: the guard blocks a DNS lookup, a TCP connect by address and a UDP
send; loopback still works; a child started the way the worker starts the converter
(guard_site on PYTHONPATH) is guarded too. Nothing is actually sent: blocked calls fail before
any packet leaves.
"""
import os
import subprocess
import sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
trainer = os.path.join(root, "trainer")
passed = 0


def run(code, pythonpath):
    env = dict(os.environ, PYTHONPATH=pythonpath)
    r = subprocess.run([sys.executable, "-c", code], env=env, capture_output=True, text=True)
    return r.stdout.strip()


def check(what, code, expect, pythonpath=trainer, prefix="import netguard\n"):
    global passed
    out = run(prefix + code, pythonpath)
    if out != expect:
        raise SystemExit(f"FAIL: {what}: got {out!r}, want {expect!r}")
    passed += 1
    print("  ok ", what)


BLOCKED = """
import socket
try:
    {}
    print("ALLOWED")
except PermissionError:
    print("BLOCKED")
except OSError as e:
    print("ALLOWED")  # reached the network stack
"""

check("DNS lookup blocked", BLOCKED.format("socket.getaddrinfo('huggingface.co', 443)"), "BLOCKED")
check("TCP connect to an address blocked", BLOCKED.format("socket.create_connection(('1.1.1.1', 443), timeout=1)"), "BLOCKED")
check("UDP send blocked", BLOCKED.format("socket.socket(socket.AF_INET, socket.SOCK_DGRAM).sendto(b'x', ('8.8.8.8', 53))"), "BLOCKED")
check("urllib blocked", BLOCKED.format("__import__('urllib.request').request.urlopen('https://example.com', timeout=1)"
                                       ).replace("except PermissionError", "except (PermissionError, __import__('urllib.error').error.URLError)"),
      "BLOCKED")
check("loopback still works", """
import socket
s = socket.socket(); s.bind(('127.0.0.1', 0)); s.listen(1)
c = socket.create_connection(s.getsockname(), timeout=2); print("OK"); c.close(); s.close()
""", "OK")
check("converter child is guarded via guard_site", BLOCKED.format("socket.getaddrinfo('example.com', 80)"), "BLOCKED",
      pythonpath=os.path.join(trainer, "guard_site"), prefix="")
check("without the guard the same call is not blocked (control)",
      BLOCKED.format("socket.socket(socket.AF_INET, socket.SOCK_DGRAM).sendto(b'', ('127.0.0.1', 9))"), "ALLOWED",
      pythonpath="", prefix="")
print(f"{passed}/{passed} network guard checks passed")
