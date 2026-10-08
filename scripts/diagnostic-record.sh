#!/bin/sh
set -eu
umask 077

usage()
{
    printf '%s\n' "Usage: sh scripts/diagnostic-record.sh NAME [--seconds 1..60] [--baseline 0..30] [--pid PID] [--gpu] [--no-windowserver] [--arch x86_64|i386] [--snapshot gl-fbo|gl-fbo-state|gl-blit] [--cpu-copy row-flip|linear] [--convert native|native-vex|native-cache|native-vex-cache]" >&2
    exit 2
}

fail()
{
    printf '%s\n' "$*" >&2
    exit 1
}

number()
{
    case "$1" in ''|*[!0-9]*) usage ;; esac
    [ "${#1}" -le 10 ] || usage
    case "$1" in 0) ;; 0*) usage ;; esac
    [ "$1" -ge "$2" ] && [ "$1" -le "$3" ] || usage
}

[ "$#" -ge 1 ] || usage
NAME=$1
shift
case "$NAME" in ''|*[!a-zA-Z0-9_-]*) usage ;; esac
DURATION=60
BASELINE=0
ARCH=x86_64
BACKEND=gl-fbo
COPY=row-flip
CONVERT=native
GPU=0
WINDOWSERVER=1
TARGET_PIDS=
PID_COUNT=0
while [ "$#" -gt 0 ]; do
    case "$1" in
        --gpu) GPU=1; shift; continue ;;
        --no-windowserver) WINDOWSERVER=0; shift; continue ;;
    esac
    [ "$#" -ge 2 ] || usage
    case "$1" in
        --seconds) number "$2" 1 60; DURATION=$2 ;;
        --baseline) number "$2" 0 30; BASELINE=$2 ;;
        --pid)
            number "$2" 1 2147483647
            PID_COUNT=$((PID_COUNT + 1))
            [ "$PID_COUNT" -le 15 ] || usage
            TARGET_PIDS="$TARGET_PIDS $2" ;;
        --arch) case "$2" in x86_64|i386) ARCH=$2 ;; *) usage ;; esac ;;
        --snapshot) case "$2" in gl-fbo|gl-fbo-state|gl-blit) BACKEND=$2 ;; *) usage ;; esac ;;
        --cpu-copy) case "$2" in row-flip|linear) COPY=$2 ;; *) usage ;; esac ;;
        --convert) case "$2" in native|native-vex|native-cache|native-vex-cache) CONVERT=$2 ;; *) usage ;; esac ;;
        *) usage ;;
    esac
    shift 2
done

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BUILD="$ROOT/build/$ARCH"
RECORDER="$BUILD/tinyrec-media-probe"
CPU="$BUILD/cpu-monitor"
GPU_MONITOR="$BUILD/gpu-monitor"
[ -x "$RECORDER" ] || fail "Recorder missing: $RECORDER"
[ -x "$CPU" ] || fail "CPU monitor missing: $CPU"
if [ "$GPU" -eq 1 ]; then
    [ -x "$GPU_MONITOR" ] || fail "GPU monitor missing: $GPU_MONITOR"
fi
WS_PID=
if [ "$WINDOWSERVER" -eq 1 ]; then
    WS_PID=$(ps -axo pid,comm | awk '$NF ~ /(^|\/)WindowServer$/ {print $1}')
    case "$WS_PID" in
        ''|*[!0-9]*) fail "WindowServer PID unavailable; use --no-windowserver only if that diagnostic is intentionally omitted." ;;
    esac
fi

mkdir -p "$ROOT/artifacts"
RUN="$ROOT/artifacts/$NAME"
mkdir "$RUN" || fail "Cannot create exclusive diagnostic directory: $RUN"
CHILDREN=
WATCHDOG=
cleanup()
{
    trap '' INT TERM
    if [ -p "$RUN/start" ]; then rm "$RUN/start"; fi
    for pid in $CHILDREN $WATCHDOG; do
        if kill -0 "$pid" 2>/dev/null; then
            kill -TERM "$pid" 2>/dev/null || :
        fi
    done
    if [ -n "$CHILDREN$WATCHDOG" ]; then sleep 1; fi
    for pid in $CHILDREN $WATCHDOG; do
        if kill -0 "$pid" 2>/dev/null; then
            kill -KILL "$pid" 2>/dev/null || :
        fi
        wait "$pid" 2>/dev/null || :
    done
}
interrupted()
{
    if [ -f "$RUN/timeout" ]; then
        printf '%s\n' "Diagnostic watchdog expired; output is not qualified." >&2
        exit 124
    fi
    printf '%s\n' "Diagnostic interrupted; output is not qualified." >&2
    exit 143
}
trap cleanup 0
trap interrupted INT TERM
LIMIT=$((BASELINE + DURATION + 30))
(
    trap 'exit 0' INT TERM
    remaining=$LIMIT
    while [ "$remaining" -gt 0 ]; do
        sleep 1
        remaining=$((remaining - 1))
    done
    printf '%s\n' "watchdog_limit_seconds=$LIMIT" > "$RUN/timeout"
    kill -TERM "$$"
) &
WATCHDOG=$!

printf 'seconds=%s\nbaseline_seconds=%s\narch=%s\nsnapshot=%s\ncpu_copy=%s\nconvert=%s\ngpu=%s\nwindowserver_pid=%s\ntarget_pids=%s\n' \
    "$DURATION" "$BASELINE" "$ARCH" "$BACKEND" "$COPY" "$CONVERT" "$GPU" "$WS_PID" "$TARGET_PIDS" > "$RUN/options.txt"
printf 'recorder_md5=' >> "$RUN/options.txt"
md5 -q "$RECORDER" >> "$RUN/options.txt"

start_telemetry()
{
    duration=$1
    prefix=$2
    shift 2
    "$CPU" "$duration" "$@" > "$RUN/$prefix-cpu.csv" 2> "$RUN/$prefix-cpu-errors.log" &
    CPU_PID=$!
    CHILDREN="$CHILDREN $CPU_PID"
    GPU_PID=
    TOP_PID=
    if [ "$GPU" -eq 1 ]; then
        "$GPU_MONITOR" "$duration" > "$RUN/$prefix-gpu.csv" 2> "$RUN/$prefix-gpu-errors.log" &
        GPU_PID=$!
        CHILDREN="$CHILDREN $GPU_PID"
    fi
    if [ "$WINDOWSERVER" -eq 1 ]; then
        top -l "$((duration + 1))" -s 1 -pid "$WS_PID" \
            -stats pid,command,cpu,threads,time > "$RUN/$prefix-windowserver.txt" 2> "$RUN/$prefix-windowserver-errors.log" &
        TOP_PID=$!
        CHILDREN="$CHILDREN $TOP_PID"
    fi
}

wait_telemetry()
{
    for pid in $CPU_PID $GPU_PID $TOP_PID; do
        status=0
        wait "$pid" || status=$?
        pending=
        for child in $CHILDREN; do
            if [ "$child" != "$pid" ]; then pending="$pending $child"; fi
        done
        CHILDREN=$pending
        if [ "$status" -ne 0 ]; then
            fail "Diagnostic collector failed; inspect $RUN"
        fi
    done
    CHILDREN=
}

if [ "$BASELINE" -gt 0 ]; then
    printf '%s\n' "Collecting baseline without recorder."
    # With no target PID, measure the launcher and aggregate core load.
    start_telemetry "$BASELINE" baseline "$$" $TARGET_PIDS
    wait_telemetry
fi

mkfifo "$RUN/start"
(
    read -r signal < "$RUN/start"
    exec "$RECORDER" capture --snapshot "$BACKEND" --refresh-drawable 1 \
        --pipeline 1 --convert "$CONVERT" --width 1680 --height 1050 \
        --fps 60 --frames "$((DURATION * 60))" --threads 2 \
        --timeout "$((DURATION + 20))" --cpu-copy "$COPY" --output "$RUN/recording.mov"
) > "$RUN/recording.log" 2>&1 &
RECORD_PID=$!
CHILDREN="$RECORD_PID"
printf 'recorder_pid=%s\nsampling_lead_seconds=1\n' "$RECORD_PID" >> "$RUN/options.txt"
start_telemetry "$((DURATION + 1))" recording "$RECORD_PID" $TARGET_PIDS
sleep 1
printf 'start\n' > "$RUN/start"
rm "$RUN/start"
printf 'Recording and collecting diagnostics: %s\n' "$RUN"
record_status=0
wait "$RECORD_PID" || record_status=$?
# Keep only outstanding children; never signal a completed recorder PID.
CHILDREN="$CPU_PID $GPU_PID $TOP_PID"
if [ "$record_status" -ne 0 ]; then
    fail "Recorder failed; inspect $RUN/recording.log"
fi
wait_telemetry
printf 'Recording and collectors finished. Verify CFR/content separately: %s\n' "$RUN"
