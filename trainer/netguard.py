"""No network for the training worker (Phase 8).

The app and its helpers are blocked by a Windows Firewall rule the installer adds, but training
runs on your system Python, which must stay free for your other uses. So the worker blocks the
network itself, as its first import: any connection or name lookup that is not to this PC
(127.0.0.1 / ::1) raises PermissionError. The llama.cpp converter it starts gets the same guard
through trainer/guard_site/sitecustomize.py on PYTHONPATH.

    python -c "import netguard, socket; socket.create_connection(('example.com', 80))"  -> PermissionError
"""
import socket

_LOCAL = {"127.0.0.1", "::1", "localhost"}


def _is_local(address):
    host = address[0] if isinstance(address, tuple) and address else address
    return isinstance(host, str) and (host in _LOCAL or host.startswith("127."))


def _blocked(what):
    raise PermissionError(f"TaskHearing training is offline: {what} is blocked")


_connect = socket.socket.connect
_connect_ex = socket.socket.connect_ex
_sendto = socket.socket.sendto
_getaddrinfo = socket.getaddrinfo


def _guard_connect(self, address):
    if self.family in (socket.AF_INET, socket.AF_INET6) and not _is_local(address):
        _blocked(f"connecting to {address!r}")
    return _connect(self, address)


def _guard_connect_ex(self, address):
    if self.family in (socket.AF_INET, socket.AF_INET6) and not _is_local(address):
        _blocked(f"connecting to {address!r}")
    return _connect_ex(self, address)


def _guard_sendto(self, data, *args):
    address = args[-1] if args else None
    if self.family in (socket.AF_INET, socket.AF_INET6) and not _is_local(address):
        _blocked(f"sending to {address!r}")
    return _sendto(self, data, *args)


def _guard_getaddrinfo(host, *args, **kw):
    if host is not None and not _is_local(host if isinstance(host, str) else host.decode(errors="replace")):
        _blocked(f"looking up {host!r}")
    return _getaddrinfo(host, *args, **kw)


socket.socket.connect = _guard_connect
socket.socket.connect_ex = _guard_connect_ex
socket.socket.sendto = _guard_sendto
socket.getaddrinfo = _guard_getaddrinfo
socket.gethostbyname = lambda host: _guard_getaddrinfo(host, None)[0][4][0]
INSTALLED = True
