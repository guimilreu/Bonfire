#!/usr/bin/env python3
"""measure.py SENT RECEIVED: how long each event took to reach the game, and how many were joined on the way."""
import sys

def read(path):
    rows = [line.split() for line in open(path)]
    return [(r[0], int(r[1]), int(r[2])) for r in rows if len(r) == 3]

sent, received = read(sys.argv[1]), read(sys.argv[2])
for kind in "MK":
    went = [r for r in sent if r[0] == kind]
    came = [r for r in received if r[0] == kind]
    if not went:
        continue
    late, at = [], 0
    for _, value, time in came:
        # A joined event carries the position of the last one, and positions repeat: the newest one that fits is it.
        match = max((i for i in range(at, len(went)) if went[i][1] == value and went[i][2] <= time), default=None)
        if match is not None:
            late.append((time - went[match][2]) / 10)
            at = match + 1
    late.sort()
    name = {"M": "mouse", "K": "key"}[kind]
    if not late:
        print(f"{name}: nothing arrived")
        continue
    print(f"{name}: sent {len(went)}, arrived {len(came)}, median {late[len(late)//2]:.0f} us, "
          f"p95 {late[len(late)*95//100]:.0f} us, p99 {late[len(late)*99//100]:.0f} us, max {late[-1]:.0f} us")
raw = [r for r in received if r[0] == "R"]
if raw:
    print(f"raw mouse: {len(raw)} events, sum of the movement {sum(r[1] for r in raw)}")
