#!/bin/bash
# Runs the DX11 probe with the DXMT logs on and prints the summary.
# Usage: probe-run.sh <label> [VAR=value ...]   e.g. probe-run.sh d2 DXMT_CONFIG=d3d11.maxDrawableCount=2
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
RESULTS="$ROOT/lab/results"
LABEL="$1"
shift
mkdir -p "$RESULTS"

env "$@" \
  DXMT_PRESENT_LOG="$RESULTS/probe-$LABEL-presents.csv" \
  DXMT_FRAME_LOG="Z:${RESULTS//\//\\}\\probe-$LABEL.csv" \
  "$ROOT/.build/debug/bonfire" run --prefix f0-test "$ROOT/lab/dx11-probe/probe.exe" 1500 >/dev/null 2>&1 &
RUN=$!

# macOS gives no frames to a covered window, so the probe has to be in front.
# A single activation sometimes arrives before the window exists; repeating it solves that.
for _ in 1 2 3 4 5 6 7 8 9 10; do
  sleep 1
  PROBE_PID="$(pgrep -f 'dx11-probe/probe.exe' | tail -1)"
  osascript -e "tell application \"System Events\" to set frontmost of (first process whose unix id is $PROBE_PID) to true" 2>/dev/null || true
done
wait "$RUN" || true

python3 "$ROOT/lab/frametime/report.py" "$RESULTS/probe-$LABEL.csv" "$RESULTS/probe-$LABEL-presents.csv" 600
