#!/usr/bin/env python3
"""Summarizes the DXMT CSVs, in ms.

DXMT_FRAME_LOG gives the frame time and the cost of each stage. With the DXMT_PRESENT_LOG CSV, it also
prints the delay of each frame from the game calling Present to the frame reaching the screen.
"""
import csv
import sys


def percentile(sorted_values, p):
    index = min(len(sorted_values) - 1, round(p / 100 * (len(sorted_values) - 1)))
    return sorted_values[index]


def summarize(label, values_ns):
    values = sorted(v / 1e6 for v in values_ns)
    mean = sum(values) / len(values)
    print(f"{label:<18} {mean:8.2f} {percentile(values, 50):8.2f} {percentile(values, 99):8.2f} {values[-1]:8.2f}")


def main():
    if len(sys.argv) < 2:
        sys.exit("usage: report.py <frames.csv> [presents.csv] [initial_frames_to_skip]")
    args = sys.argv[2:]
    presents_path = args.pop(0) if args and not args[0].isdigit() else None
    skip = int(args[0]) if args else 60
    with open(sys.argv[1], newline="") as f:
        rows = list(csv.DictReader(f))[skip:]
    if len(rows) < 2:
        sys.exit("not enough frames in the file")

    stamps = [int(r["t_ns"]) for r in rows]
    frametimes = [b - a for a, b in zip(stamps, stamps[1:])]
    seconds = (stamps[-1] - stamps[0]) / 1e9
    mean_ms = sum(frametimes) / len(frametimes) / 1e6
    # Hitch: a frame that took more than twice the session average.
    hitches = sum(1 for ft in frametimes if ft / 1e6 > 2 * mean_ms)

    print(f"{len(rows)} frames in {seconds:.1f} s, {len(frametimes) / seconds:.1f} fps, {hitches} hitches")
    print(f"configured frame queue: {rows[-1]['latency']}")
    print(f"{'stage (ms)':<18} {'mean':>8} {'p50':>8} {'p99':>8} {'max':>8}")
    summarize("frametime", frametimes)
    for label, column in [
        ("commit", "commit_ns"),
        ("sync", "sync_ns"),
        ("encode prepare", "encode_prepare_ns"),
        ("encode flush", "encode_flush_ns"),
        ("drawable wait", "drawable_block_ns"),
        ("queue wait", "present_latency_ns"),
    ]:
        summarize(label, [int(r[column]) for r in rows])

    if presents_path:
        # Both tables have one row per present, in the same order: seq on the Metal side is frame on the D3D side.
        with open(presents_path, newline="") as f:
            presents = {int(r["seq"]): r for r in csv.DictReader(f)}
        delays, dropped = [], 0
        for r in rows:
            present = presents.get(int(r["frame"]))
            if present is None:
                continue
            if float(present["presented_s"]) == 0:
                dropped += 1
                continue
            on_glass_ns = (float(present["presented_s"]) - float(present["encoded_s"])) * 1e9
            delays.append(int(r["present_to_encode_ns"]) + on_glass_ns)
        if delays:
            summarize("Present to screen", delays)
        print(f"frames dropped before the screen: {dropped}")


if __name__ == "__main__":
    main()
