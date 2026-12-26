#!/usr/bin/env python3
"""Delay from input to screen, in ms, of one run of the latency probe.

usage: report.py <output of the probe> <DXMT_FRAME_LOG csv> <DXMT_PRESENT_LOG csv> [initial frames to skip]
"""
import csv
import sys


def line(label, values):
    values = sorted(values)
    at = lambda p: values[round(p * (len(values) - 1))]
    print(f"{label:<17} mean {sum(values) / len(values):6.2f}   p50 {at(0.5):6.2f}   p99 {at(0.99):6.2f}")


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    skip = int(sys.argv[4]) if len(sys.argv) > 4 else 120
    samples, events = {}, []
    for text in open(sys.argv[1]):
        kind, *numbers = text.split()[:3] or [""]
        if kind == "sample":
            samples[int(numbers[0])] = int(numbers[1]) / 1e6
        elif kind == "event":
            events.append((int(numbers[0]), int(numbers[1]) / 1e6))
    rows = list(csv.DictReader(open(sys.argv[2], newline="")))
    presents = list(csv.DictReader(open(sys.argv[3], newline="")))
    # The row of a frame is written right after its present is encoded: the smallest distance is that of the clocks.
    pairs = list(zip(rows, presents))
    offset = min(int(r["t_ns"]) / 1e6 - float(p["encoded_s"]) * 1e3 for r, p in pairs)
    screen = {i: float(p["presented_s"]) * 1e3 + offset for i, (_, p) in enumerate(pairs) if float(p["presented_s"])}
    called = {i: (int(r["t_ns"]) - int(r["present_to_encode_ns"])) / 1e6 for i, (r, _) in enumerate(pairs)}
    used = [i for i in sorted(screen) if i >= skip and i in samples]
    if len(used) < 60:
        sys.exit("not enough frames reached the screen: was the window covered?")
    steps = [screen[b] - screen[a] for a, b in zip(used, used[1:])]
    usual = sorted(steps)[len(steps) // 2]
    print(f"{len(used)} frames, {1e3 * len(steps) / sum(steps):.1f} fps, "
          f"{sum(s > 1.5 * usual for s in steps)} late, {len(pairs) - len(screen)} never shown")
    line("event to screen", [screen[f] - t for f, t in events if f in screen and f >= skip])
    line("input to screen", [screen[i] - samples[i] for i in used])
    line("Present to screen", [screen[i] - called[i] for i in used])


if __name__ == "__main__":
    main()
