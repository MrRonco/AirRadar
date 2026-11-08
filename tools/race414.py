#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""HIL item 24: hunt the request gate's peek/FIONREAD race (docs/TESTING.md).

v7.3.0's gate peeked the socket and then read FIONREAD. A request that landed
between the two calls looked like a head split across segments, and a normal
GET /api/state got "414 URI Too Long", about 1 time in 400. Sequential curl
never showed it, because curl sends straight after connecting. This client
opens the window on purpose:

    repeat N times:
        connect to HOST:PORT
        wait a random 0-4 ms
        send one ~150-byte authenticated GET /api/state in a single write
        read the status line, then close

It prints a count per status line and exits 1 unless every reply was 200.
Pass: 0 x 414 (and nothing but 200) in 2000 tries.

    tools/race414.py HOST USER:PASS [--tries 2000] [--port 80]

HOST is a name or address the panel answers to (its Host check, rule 15, refuses
anything else). The user is "admin"; PASS is the panel's Web & API password.
With no password set, any USER:PASS is accepted and ignored. Give "-" instead
of USER:PASS to be prompted, which keeps the password out of shell history.
There are deliberately no defaults for either: nothing about a real panel
belongs in this repo.
"""
import argparse
import base64
import collections
import getpass
import random
import socket
import sys
import time

MAX_DELAY_S = 0.004   # the window: connect, then up to 4 ms before the write
TIMEOUT_S = 4.0
STATUS_READ = 64      # the status line fits; the rest of the reply is ignored


def build_request(host: str, cred: str) -> bytes:
    auth = base64.b64encode(cred.encode()).decode()
    return (f"GET /api/state HTTP/1.1\r\nHost: {host}\r\n"
            f"Authorization: Basic {auth}\r\nConnection: close\r\n\r\n").encode()


def one_try(host: str, port: int, req: bytes) -> str:
    try:
        with socket.create_connection((host, port), timeout=TIMEOUT_S) as s:
            # Pacing for the race, not for security.
            time.sleep(random.uniform(0, MAX_DELAY_S))  # noqa: S311
            s.sendall(req)
            head = s.recv(STATUS_READ)
    except OSError as e:
        return f"error: {type(e).__name__}"
    line = head.split(b"\r\n", 1)[0].decode("latin-1", "replace")
    return line or "error: closed without a reply"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("host", help="a name or address the panel answers to")
    ap.add_argument("cred", help='USER:PASS for Basic auth, or "-" to be prompted')
    ap.add_argument("--tries", type=int, default=2000)
    ap.add_argument("--port", type=int, default=80)
    a = ap.parse_args()
    if a.tries < 1 or not 0 < a.port < 65536:
        ap.error("--tries must be at least 1 and --port in 1-65535")
    cred = a.cred
    if cred == "-":
        cred = "admin:" + getpass.getpass("Web & API password: ")
    if ":" not in cred:
        ap.error("cred must be USER:PASS")
    req = build_request(a.host, cred)
    counts = collections.Counter(one_try(a.host, a.port, req) for _ in range(a.tries))
    for line, n in counts.most_common():
        print(f"{n:6d}  {line}")
    ok = sum(n for line, n in counts.items() if line.split(" ")[1:2] == ["200"])
    print(f"{a.tries} tries, {ok} x 200, {a.tries - ok} other")
    return 0 if ok == a.tries else 1


if __name__ == "__main__":
    sys.exit(main())
