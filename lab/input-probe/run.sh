#!/bin/bash
# Measures the input delay of an engine. Usage: run.sh ENGINE PREFIX wait|frame mouse|key [COUNT] [HERTZ]
set -euo pipefail
cd "$(dirname "$0")"
OUT="$(mktemp -d)"
trap 'rm -rf "${OUT:?}"' EXIT
FOCUS="$([ "$4" = key ] && echo 1 || true)" COUNT="${5:-600}" HERTZ="${6:-125}"
export WINEPREFIX="$2" WINEDEBUG="${WINEDEBUG:--all}" WINEMSYNC=1 DYLD_FALLBACK_LIBRARY_PATH="$1/lib:/usr/local/lib:/usr/lib"
"$1/bin/wine" probe.exe "$3" "$((COUNT / HERTZ + 3))" ${FOCUS:+focus} > "$OUT/received" &
pid=$!
for _ in $(seq 100); do grep -q ready "$OUT/received" && break; sleep 0.1; done
sleep 1
./inject "$pid" "$4" "$COUNT" "$HERTZ" > "$OUT/sent"
wait "$pid"
./measure.py "$OUT/sent" "$OUT/received"
