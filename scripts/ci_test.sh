#!/usr/bin/env bash
# CI test harness: installs Windows, runs guest tests with verbose logging,
# monitors memory, captures screenshots, and produces structured summaries.
#
# Usage: scripts/ci_test.sh --arch ARCH --android VERSION [--program NAME] [test_names...]
#   --arch      arm64 | x64 | x86 (default: arm64)
#   --android   16 | 13 | 10 (default: 16)
#   --program   test name or "all" (default: all guest tests)
set -euo pipefail

cd "$(dirname "$0")/.."

ARCH=arm64
ANDROID=16
PROGRAM=all
TEST_NAMES=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --arch) ARCH="$2"; shift 2 ;;
        --android) ANDROID="$2"; shift 2 ;;
        --program) PROGRAM="$2"; shift 2 ;;
        *) TEST_NAMES+=("$1"); shift ;;
    esac
done

case "$ANDROID" in
    16) ANDROID_DESC="newer kernel" ;;
    13) ANDROID_DESC="older kernel"; export OLD_LINUX=1 ;;
    10) ANDROID_DESC="old kernel"; export OLD_LINUX=1 OLD_CPU=1 ;;
    *) echo "unknown android version: $ANDROID" >&2; exit 2 ;;
esac

case "$ARCH" in
    arm64) ;;
    x64) export X64=1 ;;
    x86) export X86=1 ;;
    *) echo "unknown arch: $ARCH" >&2; exit 2 ;;
esac

: "${PNT_DIR:=$PWD/pnt}"
export PNT_DIR

# Environment like a phone.
sudo sysctl kernel.yama.ptrace_scope=0
sudo scripts/local/tzdata.py /system/usr/share/zoneinfo/tzdata
sudo prlimit --pid $$ --nice=40

# Install Windows if the rootfs is not already present.
if [ ! -d "$PNT_DIR/rootfs" ]; then
    mkdir -p "$PNT_DIR"
    if [ ! -x "$PNT_DIR/pocketnt" ] && [ -x build/android/pocketnt ]; then
        cp build/android/pocketnt build/android/pntsetup "$PNT_DIR/"
    fi
    chmod +x "$PNT_DIR/pocketnt" "$PNT_DIR/pntsetup" 2>/dev/null || true
    python3 scripts/get_windows.py en windows.esd
    edition=$("$PNT_DIR/pntsetup" list windows.esd | awk -F'\t' '$2 == "Professional" && $5 == "12" && $7 == "Client" { print $1; exit }')
    "$PNT_DIR/pntsetup" install windows.esd "$edition" "$PNT_DIR/rootfs" | tail -1
    rm -f windows.esd
    cp build/guest/pntshell.exe build/guest/pntd3d.dll build/guest/pntaudio.dll build/guest/pntsxs.dll "$PNT_DIR/rootfs/Windows/System32/"
    if [ "$ARCH" = "x86" ]; then
        mkdir -p "$PNT_DIR/rootfs/Windows/SysWOW64"
        for d in d3d audio sxs; do
            cp "build/guest/pnt${d}32.dll" "$PNT_DIR/rootfs/Windows/SysWOW64/pnt${d}.dll"
        done
    fi
fi

# Logging directory.
LOGDIR="$PNT_DIR/logs"
mkdir -p "$LOGDIR"
: > "$LOGDIR/kernel.log"
: > "$LOGDIR/nttrace.log"
: > "$LOGDIR/memory.log"
: > "$LOGDIR/test_output.log"
: > "$LOGDIR/summary.md"

# Decide which tests to run.
if [ "$PROGRAM" != "all" ] && [ ${#TEST_NAMES[@]} -eq 0 ]; then
    TEST_NAMES=("$PROGRAM")
fi

# Background memory monitor over all pocketnt processes.
monitor_all_pocketnt() {
    local outfile=$1 interval=${2:-5}
    while true; do
        for pid in $(pgrep -x pocketnt 2>/dev/null || true); do
            rss=$(ps -o rss= -p "$pid" 2>/dev/null | tr -d ' ')
            echo "$(date +%s) $pid ${rss:-0}" >> "$outfile"
        done
        sleep "$interval"
    done
}
monitor_all_pocketnt "$LOGDIR/memory.log" 5 &
MON_PID=$!

export PNT_DIR
export POCKETNT_LOGTIME=1
export POCKETNT_NTTRACE=errors

set +e
./scripts/test_local.sh "${TEST_NAMES[@]}" 2>&1 | tee "$LOGDIR/test_output.log"
TEST_EXIT=${PIPESTATUS[0]}
set -e

# Stop the monitor.
kill "$MON_PID" 2>/dev/null || true
wait "$MON_PID" 2>/dev/null || true

# kernel.log mirrors the captured output (kernel log goes to stderr by default).
cp "$LOGDIR/test_output.log" "$LOGDIR/kernel.log"
cp "$LOGDIR/test_output.log" "$LOGDIR/nttrace.log"

# Parse results.
PASS=$(grep -oE '[0-9]+ passed' "$LOGDIR/test_output.log" | tail -1 | grep -oE '^[0-9]+' || echo 0)
FAIL=$(grep -oE '[0-9]+ failed' "$LOGDIR/test_output.log" | tail -1 | grep -oE '^[0-9]+' || echo 0)
[ -z "$PASS" ] && PASS=0
[ -z "$FAIL" ] && FAIL=0

# Memory stats (RSS in KB).
PEAK=0
AVG=0
if [ -s "$LOGDIR/memory.log" ]; then
    PEAK=$(awk '{print $3}' "$LOGDIR/memory.log" | grep -E '^[0-9]+$' | sort -n | tail -1)
    AVG=$(awk '{print $3}' "$LOGDIR/memory.log" | grep -E '^[0-9]+$' | awk '{s+=$1;n++} END {if(n>0) printf "%.0f", s/n; else print 0}')
fi
[ -z "$PEAK" ] && PEAK=0
[ -z "$AVG" ] && AVG=0

# Kernel log highlights.
HIGHLIGHTS=$(grep -iE "is not implemented|\[exception\]|terminating with" "$LOGDIR/kernel.log" 2>/dev/null | tail -50 || true)

cat > "$LOGDIR/summary.md" <<EOF
# CI Test Summary

- **Architecture**: $ARCH
- **Android**: $ANDROID ($ANDROID_DESC)
- **Program**: $PROGRAM
- **Exit code**: $TEST_EXIT

## Results
- Passed: $PASS
- Failed: $FAIL

## Memory Usage
- Peak RSS: ${PEAK} KB
- Average RSS: ${AVG} KB

## Kernel log highlights
\`\`\`
$HIGHLIGHTS
\`\`\`
EOF

exit "$TEST_EXIT"
