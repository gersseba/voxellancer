#!/bin/sh
# Runs the real client against a UI script (default test/ui-scripts/conquest-smoke.txt), saves
# frames as PNG in $VL_SHOT_DIR (default /tmp/vlshots) and prints the PASS/FAIL log.
# Opens a game window. Usage: tools/conquest-ui-test.sh [script] [build-dir]
set -e
cd "$(dirname "$0")/.."
SCRIPT="${1:-test/ui-scripts/conquest-smoke.txt}"
BUILD="${2:-build/macos}"
export VL_SHOT_DIR="${VL_SHOT_DIR:-/tmp/vlshots}"
export VL_SCRIPT="$SCRIPT"
# Lets scripts end a fight with `endcombat win|lose`.
export VL_CONQUEST_DEBUG=1
export VL_CONQUEST_SAVE=off
rm -rf "$VL_SHOT_DIR" && mkdir -p "$VL_SHOT_DIR"
"$BUILD/voxellancer" -nointro > "$VL_SHOT_DIR/game.log" 2>&1 &
PID=$!
# Poll for the script to finish; give up after 3 minutes.
i=0
while kill -0 "$PID" 2>/dev/null && [ $i -lt 180 ]; do sleep 1; i=$((i+1)); done
kill -0 "$PID" 2>/dev/null && kill "$PID"
python3 - "$VL_SHOT_DIR" <<'PY'
import sys, glob, subprocess
for f in sorted(glob.glob(sys.argv[1] + "/*.ppm")):
    subprocess.run(["sips", "-s", "format", "png", f, "--out", f[:-4] + ".png"], capture_output=True)
PY
cat "$VL_SHOT_DIR/log.txt"
grep -q "RESULT PASS" "$VL_SHOT_DIR/log.txt"
