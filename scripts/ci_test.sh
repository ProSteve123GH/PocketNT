#!/usr/bin/env bash
# Runs Windows programs against the PocketNT kernel on a Linux computer, for CI.
#
#   scripts/ci_test.sh [--arch ARCH] [--android VERSION] [--program NAME] [MORE...]
#
#   --arch     arm64 (default) | x64 | x86    how the kernel is built and simulated
#   --android  16 (default) | 13 | 10         the Android it is made like: 13 is OLD_LINUX=1,
#                                            10 is OLD_LINUX=1 OLD_CPU=1
#   --program  a name in tests/programs/programs.tsv, "all", or a Windows path such as
#              'C:\Windows\System32\notepad.exe'. More names or paths may follow as arguments.
#
# For a Windows path that is not in the manifest, these describe it:
#   --kind gui|console   (default: console for cmd.exe and other console programs, else gui)
#   --expect TEXT        text its output must have (console programs)
#   --timeout SECONDS    how long it may run (default 90)
#   --args "ARGS"        its command line
#
# What it does for each program:
#   - finds it in the Windows root (C: is $PNT_DIR/rootfs), and skips it when it is not there;
#   - starts it under a virtual display (Xvfb), with a timeout (90 s by default);
#   - a GUI program is left running for the timeout, then a screenshot is taken and it is ended;
#     a console program keeps its output, which is searched for the expected text;
#   - records PASS / FAIL / SKIP / TIMEOUT, the exit code, the time and the memory peak.
#
# It needs what a phone has (the workflows set this up too): the time zones,
# "sudo sysctl kernel.yama.ptrace_scope=0" and "sudo prlimit --pid $$ --nice=40".
# PNT_DIR (default ./pnt) holds pocketnt, pntsetup and rootfs/, made by pntsetup.
#
# The logs, in $PNT_DIR/logs:
#   test_output.log   everything that was printed, with the time in front of each line
#   kernel.log        the kernel log of every program, one after another
#   memory.log        the RSS of every pocketnt process, every 5 s: time pid rss
#   summary.md        what ran, how it went, the memory, and the errors of the kernel
#   <name>.kernel.log, <name>.out, <name>.png or <name>.bmp    one program's logs and picture
#
# To add a program, see the comments in tests/programs/programs.tsv.
#
# It exits 0 when every selected program passed or was skipped, 1 when one failed or timed out.
#
# For debugging: PNT_TEST_NO_INSTALL=1 does not try to install Xvfb, PROGRAMS_FILE=...
# reads another manifest, POCKETNT_NTTRACE=errors writes more of what Windows asked for.
set -uo pipefail

REPO=$(cd "$(dirname "$0")/.." && pwd) || exit 2
cd "$REPO" || exit 2

ARCH=arm64
ANDROID=16
PROGRAM=all
EXTRA=()
ADHOC_KIND=
ADHOC_EXPECT=
ADHOC_TIMEOUT=
ADHOC_ARGS=

usage() {
    cat <<'EOF'
usage: scripts/ci_test.sh [--arch ARCH] [--android VERSION] [--program NAME] [MORE...]

  --arch     arm64 | x64 | x86      (default: arm64)
  --android  16 | 13 | 10          (default: 16)
  --program  a program in tests/programs/programs.tsv, "all", or a Windows path
             such as 'C:\Windows\System32\notepad.exe'

For a Windows path that is not in the manifest:
  --kind gui|console, --expect TEXT, --timeout SECONDS, --args "ARGS"

example: scripts/ci_test.sh --arch arm64 --android 13 --program firefox
EOF
}

while [ $# -gt 0 ]; do
    case $1 in
        --arch | --android | --program | --kind | --expect | --timeout | --args)
            if [ $# -lt 2 ]; then
                echo "ci_test.sh: $1 needs a value" >&2
                exit 2
            fi
            case $1 in
                --arch) ARCH=$2 ;;
                --android) ANDROID=$2 ;;
                --program) PROGRAM=$2 ;;
                --kind) ADHOC_KIND=$2 ;;
                --expect) ADHOC_EXPECT=$2 ;;
                --timeout) ADHOC_TIMEOUT=$2 ;;
                --args) ADHOC_ARGS=$2 ;;
            esac
            shift 2
            ;;
        -h | --help)
            usage
            exit 0
            ;;
        --)
            shift
            EXTRA+=("$@")
            break
            ;;
        -*)
            echo "ci_test.sh: unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
        *)
            EXTRA+=("$1")
            shift
            ;;
    esac
done

# The Android and the processor the kernel is made like.
case $ANDROID in
    16) ANDROID_DESC="newer kernel" ;;
    13) ANDROID_DESC="older kernel (Linux 4.14)"; export OLD_LINUX=1 ;;
    10) ANDROID_DESC="old kernel (Linux 4.14, ARMv8.0)"; export OLD_LINUX=1 OLD_CPU=1 ;;
    *)
        echo "ci_test.sh: unknown android version: $ANDROID" >&2
        exit 2
        ;;
esac
case $ARCH in
    arm64) ARCH_DESC="ARM64" ;;
    x64) ARCH_DESC="x64"; export X64=1 ;;
    x86) ARCH_DESC="x86"; export X86=1 ;;
    *)
        echo "ci_test.sh: unknown arch: $ARCH" >&2
        exit 2
        ;;
esac

: "${PNT_DIR:=$PWD/pnt}"
export PNT_DIR
LOGDIR=$PNT_DIR/logs
mkdir -p "$LOGDIR" || exit 2

PROGRAMS_FILE=${PROGRAMS_FILE:-$REPO/tests/programs/programs.tsv}

# ---------------------------------------------------------------- logging

: >"$LOGDIR/test_output.log"
: >"$LOGDIR/kernel.log"
: >"$LOGDIR/memory.log"
: >"$LOGDIR/highlights.txt"
rm -f "$LOGDIR"/*.pipe

log() {  # a line of the harness: on the screen and in test_output.log, with the time
    local ts
    printf -v ts '%(%H:%M:%S)T' -1
    printf '[%s] %s\n' "$ts" "$*"
    printf '[%s] %s\n' "$ts" "$*" >>"$LOGDIR/test_output.log"
}

trim() {  # text without the whitespace at its ends
    local s=$1
    s=${s#"${s%%[![:space:]]*}"}
    s=${s%"${s##*[![:space:]]}"}
    printf '%s' "$s"
}

log_output() {  # name line: a program's output: raw on the screen, timestamped in the log
    local ts
    printf -v ts '%(%H:%M:%S)T' -1
    printf '%s\n' "$2"
    printf '%s\n' "$2" >>"$LOGDIR/$1.out"
    printf '[%s] %s: %s\n' "$ts" "$1" "$2" >>"$LOGDIR/test_output.log"
}

RUN_START=$(date +%s)
RUN_START_HUMAN=$(date -Is)

# ---------------------------------------------------------------- the environment of a phone

as_root() {  # run a command as root, when that is possible
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
    elif command -v sudo >/dev/null 2>&1; then
        sudo -n "$@"
    else
        return 127
    fi
}

log "Android $ANDROID ($ANDROID_DESC); architecture $ARCH ($ARCH_DESC)"
log "Root $PNT_DIR; programs $PROGRAMS_FILE"

as_root sysctl kernel.yama.ptrace_scope=0 >/dev/null 2>&1 ||
    log "WARN: could not set kernel.yama.ptrace_scope=0 (no sudo, or no such setting)"
as_root scripts/local/tzdata.py /system/usr/share/zoneinfo/tzdata >/dev/null 2>&1 ||
    log "WARN: could not write the time zones to /system/usr/share/zoneinfo/tzdata"
as_root prlimit --pid $$ --nice=40 >/dev/null 2>&1 ||
    log "WARN: could not lower the priority of this process"

export POCKETNT_LOGTIME=1  # the time in front of every line of the kernel log

# ---------------------------------------------------------------- what ends the run

MON_PID=
XVFB_PID=
CURRENT_PID=
DISPLAY=

kill_tree() {  # pid signal: the children first
    local pid=$1 sig=$2 child
    for child in $(pgrep -P "$pid" 2>/dev/null); do
        kill_tree "$child" "$sig"
    done
    kill -"$sig" "$pid" 2>/dev/null || true
}

terminate() {  # pid: end it and what it started, and wait up to 5 s
    local pid=$1 i
    kill -TERM -- "-$pid" 2>/dev/null || kill_tree "$pid" TERM
    for i in 1 2 3 4 5; do
        kill -0 "$pid" 2>/dev/null || return 0
        sleep 1
    done
    log "  WARN: $pid did not end after SIGTERM; killing it"
    kill -KILL -- "-$pid" 2>/dev/null || kill_tree "$pid" KILL
}

cleanup() {
    if [ -n "${CURRENT_PID:-}" ]; then
        terminate "$CURRENT_PID"
    fi
    if [ -n "${MON_PID:-}" ]; then
        kill "$MON_PID" 2>/dev/null
        wait "$MON_PID" 2>/dev/null
    fi
    if [ -n "${XVFB_PID:-}" ]; then
        kill "$XVFB_PID" 2>/dev/null
        wait "$XVFB_PID" 2>/dev/null
    fi
    rm -f "$LOGDIR"/*.pipe 2>/dev/null
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# ---------------------------------------------------------------- the virtual display

[ -d /tmp/.X11-unix ] || as_root mkdir -p /tmp/.X11-unix 2>/dev/null || true
if ! command -v Xvfb >/dev/null 2>&1; then
    if [ "${PNT_TEST_NO_INSTALL:-0}" != 1 ] && command -v apt-get >/dev/null 2>&1; then
        log "Xvfb is not installed; installing xvfb and imagemagick"
        as_root apt-get install -y -qq xvfb imagemagick >/dev/null 2>&1 ||
            log "WARN: could not install xvfb and imagemagick"
    fi
fi
if command -v Xvfb >/dev/null 2>&1; then
    for n in 99 100 101 102 103; do
        [ -e "/tmp/.X11-unix/X$n" ] && continue
        Xvfb ":$n" -screen 0 1280x800x24 +extension GLX +render -noreset >"$LOGDIR/xvfb.log" 2>&1 &
        XVFB_PID=$!
        sleep 1
        if kill -0 "$XVFB_PID" 2>/dev/null; then
            DISPLAY=":$n"
            export DISPLAY
            log "Virtual display $DISPLAY (Xvfb, pid $XVFB_PID)"
            break
        fi
        XVFB_PID=
    done
    [ -n "$DISPLAY" ] || log "WARN: Xvfb did not start; GUI programs run without a virtual display"
else
    log "WARN: Xvfb is not available; GUI programs run without a virtual display"
fi

# ---------------------------------------------------------------- the memory monitor

monitor_memory() {  # every 5 s, the RSS (KB) of every pocketnt process: time pid rss
    local now pid rss
    while :; do
        now=$(date +%s)
        for pid in $(pgrep -x pocketnt 2>/dev/null); do
            rss=$(ps -o rss= -p "$pid" 2>/dev/null | tr -d ' ')
            printf '%s %s %s\n' "$now" "$pid" "${rss:-0}" >>"$LOGDIR/memory.log"
        done
        sleep 5
    done
}
monitor_memory &
MON_PID=$!

rss_sum() {  # the RSS (KB) of all pocketnt processes now
    local sum=0 pid rss
    for pid in $(pgrep -x pocketnt 2>/dev/null); do
        rss=$(ps -o rss= -p "$pid" 2>/dev/null | tr -d ' ')
        [ -n "$rss" ] && sum=$((sum + rss))
    done
    printf '%s' "$sum"
}

# ---------------------------------------------------------------- the manifest

M_NAME=() M_ARCH=() M_PATH=() M_ARGS=() M_KIND=() M_EXPECT=() M_TIMEOUT=()

load_manifest() {
    [ -f "$PROGRAMS_FILE" ] || return 0
    local line name arch win args kind expect timeout
    while IFS= read -r line || [ -n "$line" ]; do
        line=${line%$'\r'}
        [ -z "${line//[[:space:]]/}" ] && continue
        [[ $line =~ ^[[:space:]]*# ]] && continue
        # A tab is whitespace to read, which drops empty fields; the unit separator is not.
        IFS=$'\x1f' read -r name arch win args kind expect timeout <<<"${line//$'\t'/$'\x1f'}"
        name=${name//[[:space:]]/}
        arch=${arch//[[:space:]]/}
        win=$(trim "$win")
        args=$(trim "$args")
        kind=$(trim "$kind")
        expect=$(trim "$expect")
        [ -n "$name" ] || continue
        case $arch in
            arm64 | x64 | x86 | any) ;;
            *)
                log "WARN: $PROGRAMS_FILE: $name has arch \"$arch\"; skipping it"
                continue
                ;;
        esac
        case $kind in
            gui | console) ;;
            *)
                log "WARN: $PROGRAMS_FILE: $name has kind \"$kind\"; skipping it"
                continue
                ;;
        esac
        [ -n "$win" ] || win=$name
        timeout=${timeout//[[:space:]]/}
        case $timeout in
            '' | *[!0-9]*)
                [ -n "$timeout" ] && log "WARN: $PROGRAMS_FILE: $name has timeout \"$timeout\"; using 90"
                timeout=90
                ;;
        esac
        M_NAME+=("$name")
        M_ARCH+=("$arch")
        M_PATH+=("$win")
        M_ARGS+=("$args")
        M_KIND+=("$kind")
        M_EXPECT+=("$expect")
        M_TIMEOUT+=("$timeout")
    done <"$PROGRAMS_FILE"
}
load_manifest

SEL_NAME=() SEL_ARCH=() SEL_PATH=() SEL_ARGS=() SEL_KIND=() SEL_EXPECT=() SEL_TIMEOUT=()
RESULTS=()

has_selected() {
    local n
    for n in "${SEL_NAME[@]}"; do
        [ "$n" = "$1" ] && return 0
    done
    return 1
}

arch_ok() { [ "$1" = any ] || [ "$1" = "$ARCH" ]; }

add_selected() {  # index into the manifest
    local i=$1
    has_selected "${M_NAME[$i]}" && return
    SEL_NAME+=("${M_NAME[$i]}")
    SEL_ARCH+=("${M_ARCH[$i]}")
    SEL_PATH+=("${M_PATH[$i]}")
    SEL_ARGS+=("${M_ARGS[$i]}")
    SEL_KIND+=("${M_KIND[$i]}")
    SEL_EXPECT+=("${M_EXPECT[$i]}")
    SEL_TIMEOUT+=("${M_TIMEOUT[$i]}")
}

select_all() {
    local i
    for i in "${!M_NAME[@]}"; do
        if arch_ok "${M_ARCH[$i]}"; then
            add_selected "$i"
        else
            log "SKIP ${M_NAME[$i]} (defined for ${M_ARCH[$i]}, this run is $ARCH)"
        fi
    done
}

select_by_name() {  # name: 1 when the manifest has it
    local want=$1 i found=0
    for i in "${!M_NAME[@]}"; do
        [ "${M_NAME[$i]}" = "$want" ] || continue
        found=1
        has_selected "$want" && continue
        if arch_ok "${M_ARCH[$i]}"; then
            add_selected "$i"
        else
            log "SKIP $want (defined for ${M_ARCH[$i]}, this run is $ARCH)"
        fi
    done
    [ "$found" = 1 ]
}

is_windows_path() {
    case $1 in
        [A-Za-z]:* | *\\*) return 0 ;;
        *) return 1 ;;
    esac
}

add_adhoc() {  # a Windows path that is not in the manifest
    local path=$1 name kind
    name=$(basename "${path//\\//}")
    name=${name%.*}
    name=${name,,}
    [ -n "$name" ] || name=program
    has_selected "$name" && return
    kind=$ADHOC_KIND
    if [ -z "$kind" ]; then
        case ${path,,} in
            *.com | *.bat | *.cmd) kind=console ;;
            *) kind=gui ;;
        esac
        case $name in
            cmd | powershell | pwsh | ping | ipconfig | where | find | hostname | whoami | systeminfo | tree | chcp | ver | set)
                kind=console
                ;;
        esac
    fi
    SEL_NAME+=("$name")
    SEL_ARCH+=(any)
    SEL_PATH+=("$path")
    SEL_ARGS+=("$ADHOC_ARGS")
    SEL_KIND+=("$kind")
    SEL_EXPECT+=("$ADHOC_EXPECT")
    SEL_TIMEOUT+=("${ADHOC_TIMEOUT:-90}")
}

available_names() {
    local n out=
    for n in "${M_NAME[@]}"; do out+="${out:+, }$n"; done
    printf '%s' "$out"
}

select_any() {
    local v=$1
    if [ "$v" = all ]; then
        select_all
    elif is_windows_path "$v"; then
        add_adhoc "$v"
    elif ! select_by_name "$v"; then
        log "ERROR: no program named \"$v\" in $PROGRAMS_FILE"
        log "       available: $(available_names)"
        return 1
    fi
}
select_any "$PROGRAM" || exit 2
for x in "${EXTRA[@]}"; do
    select_any "$x" || exit 2
done

join_names() {
    local n out=
    for n in "${SEL_NAME[@]}"; do out+="${out:+, }$n"; done
    printf '%s' "${out:-none}"
}
PROGRAM_LIST=$(join_names)

# ---------------------------------------------------------------- the run

windows_to_rel() {  # C:\Windows\System32\notepad.exe -> Windows/System32/notepad.exe
    local p=$1 drive rest
    p=${p#\"}
    p=${p%\"}
    [[ $p =~ ^([A-Za-z]):[\\/]?(.*)$ ]] || return 1
    drive=${BASH_REMATCH[1]^^}
    rest=${BASH_REMATCH[2]}
    [ "$drive" = C ] || printf 'WARN: %s is not on C:; looking in the C: root\n' "$p" >&2
    rest=${rest//\\//}
    printf '%s' "${rest%/}"
}

resolve_in_root() {  # a path under rootfs, whatever the case Windows wrote it in
    local rel=$1 cur=$PNT_DIR/rootfs part match
    local parts=()
    IFS=/ read -r -a parts <<<"$rel"
    for part in "${parts[@]}"; do
        [ -z "$part" ] && continue
        if [ -e "$cur/$part" ]; then
            cur=$cur/$part
            continue
        fi
        match=$(find "$cur" -maxdepth 1 -iname "$part" -print -quit 2>/dev/null)
        [ -n "$match" ] || return 1
        cur=$match
    done
    printf '%s' "$cur"
}

SCREENSHOT=none
take_screenshot() {  # name: X's screen as PNG, and pocketnt's own display as BMP
    local name=$1
    SCREENSHOT=none
    if [ -n "${DISPLAY:-}" ]; then
        if command -v import >/dev/null 2>&1; then
            if timeout 10 import -window root "$LOGDIR/$name.png" 2>/dev/null; then
                SCREENSHOT=$LOGDIR/$name.png
            fi
        elif command -v xwd >/dev/null 2>&1 && command -v convert >/dev/null 2>&1; then
            if timeout 10 xwd -root -silent 2>/dev/null | convert xwd:- "$LOGDIR/$name.png" 2>/dev/null; then
                SCREENSHOT=$LOGDIR/$name.png
            fi
        fi
    fi
    if [ -f "$PNT_DIR/screen.bmp" ]; then
        cp -f "$PNT_DIR/screen.bmp" "$LOGDIR/$name.bmp" &&
            log "  $name: pocketnt's own display is $LOGDIR/$name.bmp"
    fi
    if [ "$SCREENSHOT" = none ]; then
        log "  $name: no screenshot of the virtual display (no import, xwd or convert)"
    else
        log "  $name: screenshot $SCREENSHOT"
    fi
}

wait_reader() {  # readers block until every writer of the pipe is gone
    local i
    for i in 1 2 3 4 5 6 7 8 9 10; do
        kill -0 "$1" 2>/dev/null || break
        sleep 1
    done
    kill "$1" 2>/dev/null
    wait "$1" 2>/dev/null
}

run_one() {  # name arch windows_path args kind expect seconds
    local name=$1 win=$3 args=$4 kind=$5 expect=$6 duration=$7
    local rel host outfile klog fifo
    local -a cmd=() extra=() prefix=()

    rel=$(windows_to_rel "$win") || {
        log "FAIL $name: \"$win\" is not a Windows path"
        RESULTS+=("$name|FAIL|0s|-|${expect//|/ }|none|not a path")
        return
    }
    host=$PNT_DIR/rootfs/$rel
    if [ ! -e "$host" ]; then
        host=$(resolve_in_root "$rel")
    fi
    if [ -z "$host" ] || [ ! -e "$host" ]; then
        log "SKIP $name (not installed: $win)"
        RESULTS+=("$name|SKIP|0s|-|${expect//|/ }|none|not installed")
        return
    fi
    if [ ! -f "$host" ]; then
        log "SKIP $name (not a file: $host)"
        RESULTS+=("$name|SKIP|0s|-|${expect//|/ }|none|not a file")
        return
    fi

    outfile=$LOGDIR/$name.out
    klog=$LOGDIR/$name.kernel.log
    fifo=$LOGDIR/$name.pipe
    : >"$outfile"
    : >"$klog"
    rm -f "$fifo"
    mkfifo "$fifo" || {
        log "FAIL $name: could not make $fifo"
        RESULTS+=("$name|FAIL|0s|-|${expect//|/ }|none|no pipe")
        return
    }
    rm -f "$PNT_DIR/screen.bmp"

    cmd=("$PNT_DIR/pocketnt" --root "$PNT_DIR/rootfs" --log "$klog" -v "$win")
    if [ -n "$args" ]; then
        read -r -a extra <<<"$args"
        cmd+=("${extra[@]}")
    fi
    command -v setsid >/dev/null 2>&1 && prefix=(setsid)

    log "RUN  $name: $win${args:+ $args} ($kind, up to ${duration}s)"
    if [ "$kind" = console ]; then
        "${prefix[@]}" timeout --signal=TERM --kill-after=5 "$duration" "${cmd[@]}" >"$fifo" 2>&1 &
    else
        "${prefix[@]}" "${cmd[@]}" >"$fifo" 2>&1 &
    fi
    local pid=$!
    CURRENT_PID=$pid
    (
        while IFS= read -r line || [ -n "$line" ]; do
            log_output "$name" "${line%$'\r'}"
        done <"$fifo"
    ) &
    local reader=$!

    local start deadline peak=0 rss now
    start=$(date +%s)
    deadline=$((start + duration))
    while kill -0 "$pid" 2>/dev/null; do
        rss=$(rss_sum)
        [ "$rss" -gt "$peak" ] && peak=$rss
        now=$(date +%s)
        if [ "$kind" = gui ] && [ "$now" -ge "$deadline" ]; then
            break
        fi
        sleep 1
    done

    local rc status note shot=none
    if [ "$kind" = gui ] && kill -0 "$pid" 2>/dev/null; then
        take_screenshot "$name"
        shot=$SCREENSHOT
        terminate "$pid"
        wait "$pid" 2>/dev/null
        rc=$?
        status=PASS
        note="ran ${duration}s, then ended"
    else
        wait "$pid" 2>/dev/null
        rc=$?
        take_screenshot "$name"
        shot=$SCREENSHOT
        if [ "$kind" = console ]; then
            if [ "$rc" -eq 124 ] || [ "$rc" -eq 137 ]; then
                status=TIMEOUT
                note="still running after ${duration}s"
            elif [ "$rc" -ne 0 ]; then
                status=FAIL
                note="exit $rc"
            elif [ -n "$expect" ] && ! grep -qF -- "$expect" "$outfile"; then
                status=FAIL
                note="expected \"$expect\" in the output"
            else
                status=PASS
                note=
            fi
        else
            if [ "$rc" -eq 0 ]; then
                status=PASS
                note="ended early"
            else
                status=FAIL
                note="exit $rc"
            fi
        fi
    fi
    # A program that ended may leave children behind, still writing to the pipe.
    kill -TERM -- "-$pid" 2>/dev/null || true
    wait_reader "$reader"
    rm -f "$fifo"
    CURRENT_PID=

    local end dur hits
    end=$(date +%s)
    dur=$((end - start))
    {
        printf '===== %s (%s) %s =====\n' "$name" "$(date -Is)" "$status"
        cat "$klog" 2>/dev/null
    } >>"$LOGDIR/kernel.log"
    hits=$(grep -icE 'is not implemented|\[exception\]|terminating with' "$klog" 2>/dev/null || true)
    grep -iE 'is not implemented|\[exception\]|terminating with' "$klog" 2>/dev/null |
        tail -50 | sed "s/^/$name: /" >>"$LOGDIR/highlights.txt"

    RESULTS+=("$name|$status|${dur}s|$rc|${expect//|/ }|$shot|${note:+$note; }peak ${peak}KB; ${hits:-0} kernel error(s)")
    log "$status $name (${dur}s, exit $rc, peak ${peak}KB):${note:+ $note}"
}

if [ "${#SEL_NAME[@]}" -eq 0 ]; then
    log "No programs selected: nothing to run"
else
    if [ ! -x "$PNT_DIR/pocketnt" ]; then
        log "ERROR: $PNT_DIR/pocketnt is not there (or is not executable)"
        log "       make it with pntsetup, or set PNT_DIR to the directory that has it"
        exit 2
    fi
    if [ ! -d "$PNT_DIR/rootfs" ]; then
        log "ERROR: $PNT_DIR/rootfs is not there (install Windows with pntsetup)"
        exit 2
    fi
    for i in "${!SEL_NAME[@]}"; do
        run_one "${SEL_NAME[$i]}" "${SEL_ARCH[$i]}" "${SEL_PATH[$i]}" "${SEL_ARGS[$i]}" \
            "${SEL_KIND[$i]}" "${SEL_EXPECT[$i]}" "${SEL_TIMEOUT[$i]}"
    done
fi

# ---------------------------------------------------------------- the summary

memory_stats() {  # peak average samples, RSS in KB, summed by time
    awk '
        { s[$1] += $3 }
        END {
            n = 0; sum = 0; max = 0
            for (t in s) { n++; sum += s[t]; if (s[t] > max) max = s[t] }
            if (n) printf "%d %.0f %d", max, sum / n, n
            else print "0 0 0"
        }
    ' "$LOGDIR/memory.log" 2>/dev/null || echo "0 0 0"
}

write_summary() {
    local end dur peak avg samples passed=0 failed=0 skipped=0 timedout=0 row st a b c d e f g
    end=$(date +%s)
    dur=$((end - RUN_START))
    read -r peak avg samples <<<"$(memory_stats)"
    for row in "${RESULTS[@]}"; do
        st=${row#*|}
        st=${st%%|*}
        case $st in
            PASS) passed=$((passed + 1)) ;;
            FAIL) failed=$((failed + 1)) ;;
            SKIP) skipped=$((skipped + 1)) ;;
            TIMEOUT) timedout=$((timedout + 1)) ;;
        esac
    done
    {
        echo "# Program Test Summary"
        echo
        echo "- **Architecture**: $ARCH ($ARCH_DESC)"
        echo "- **Android**: $ANDROID ($ANDROID_DESC)"
        echo "- **Program(s)**: $PROGRAM_LIST"
        echo "- **Started**: $RUN_START_HUMAN"
        echo "- **Ended**: $(date -Is) (${dur}s)"
        echo
        echo "## Results"
        echo
        echo "| Program | Status | Duration | Exit | Expected | Screenshot | Note |"
        echo "|---|---|---|---|---|---|---|"
        for row in "${RESULTS[@]}"; do
            IFS='|' read -r a b c d e f g <<<"$row"
            printf '| %s | %s | %s | %s | %s | %s | %s |\n' "$a" "$b" "$c" "$d" "$e" "$f" "$g"
        done
        echo
        echo "- Passed: $passed"
        echo "- Failed: $failed"
        echo "- Skipped: $skipped"
        echo "- Timed out: $timedout"
        echo
        echo "## Memory Usage"
        echo "- Peak RSS: $peak KB"
        echo "- Average RSS: $avg KB"
        echo "- Samples: $samples (every 5 s, from memory.log)"
        echo
        echo "## Kernel log highlights"
        echo '```'
        tail -50 "$LOGDIR/highlights.txt" 2>/dev/null || true
        echo '```'
    } >"$LOGDIR/summary.md"
}
write_summary
log "Summary: $LOGDIR/summary.md"

for row in "${RESULTS[@]}"; do
    st=${row#*|}
    st=${st%%|*}
    case $st in
        FAIL | TIMEOUT) exit 1 ;;
    esac
done
exit 0
