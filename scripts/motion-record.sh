#!/bin/sh
set -eu
umask 077

usage()
{
    printf '%s\n' "Usage: sh scripts/motion-record.sh NAME [native|60] [gl-fbo|gl-fbo-state|gl-blit] [row-flip|linear] [native|native-vex|native-cache|native-vex-cache]" >&2
    exit 2
}
if [ "$#" -lt 1 ] || [ "$#" -gt 5 ]; then usage; fi
NAME=$1
RATE=${2:-native}
BACKEND=${3:-gl-fbo}
COPY=${4:-row-flip}
CONVERT=${5:-native}
case "$NAME" in ''|*[!a-zA-Z0-9_-]*) usage ;; esac
case "$RATE" in native|60) ;; *) usage ;; esac
case "$BACKEND" in gl-fbo|gl-fbo-state|gl-blit) ;; *) usage ;; esac
case "$COPY" in row-flip|linear) ;; *) usage ;; esac
case "$CONVERT" in native|native-vex|native-cache|native-vex-cache) ;; *) usage ;; esac
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SCENE="$ROOT/build/x86_64/motion-scene"
RECORDER="$ROOT/build/x86_64/tinyrec-media-probe"
for tool in "$SCENE" "$RECORDER"; do
    if [ ! -x "$tool" ]; then
        printf 'Missing executable: %s\n' "$tool" >&2
        exit 1
    fi
done
mkdir -p "$ROOT/artifacts"
RUN="$ROOT/artifacts/$NAME"
mkdir "$RUN"
SCENE_PID=
RECORD_PID=
cleanup()
{
    trap '' INT TERM
    for pid in $SCENE_PID $RECORD_PID; do
        if kill -0 "$pid" 2>/dev/null; then
            kill -TERM "$pid" 2>/dev/null || :
            sleep 1
            if kill -0 "$pid" 2>/dev/null; then kill -KILL "$pid" 2>/dev/null || :; fi
        fi
        wait "$pid" 2>/dev/null || :
    done
}
trap cleanup 0
trap 'printf "%s\n" "Motion capture interrupted; not qualified." >&2; exit 143' INT TERM
"$SCENE" 30 > "$RUN/scene.log" 2>&1 &
SCENE_PID=$!
ready=0
while [ "$ready" -lt 10 ]; do
    if grep -q 'window_id=' "$RUN/scene.log"; then break; fi
    if ! kill -0 "$SCENE_PID" 2>/dev/null; then
        printf 'Scene exited before readiness; inspect %s\n' "$RUN/scene.log" >&2
        exit 1
    fi
    sleep 1
    ready=$((ready + 1))
done
if ! grep -q 'window_id=' "$RUN/scene.log"; then
    printf '%s\n' "Scene readiness timed out." >&2
    exit 1
fi
printf 'fps=%s\nsnapshot=%s\ncpu_copy=%s\nconvert=%s\nframes=600\n' \
    "$RATE" "$BACKEND" "$COPY" "$CONVERT" > "$RUN/options.txt"
"$RECORDER" capture --snapshot "$BACKEND" --pipeline 1 --convert "$CONVERT" \
    --cpu-copy "$COPY" --width 1680 --height 1050 --fps "$RATE" \
    --frames 600 --threads 2 --timeout 20 --output "$RUN/recording.mov" > "$RUN/recording.log" 2>&1 &
RECORD_PID=$!
record_status=0
wait "$RECORD_PID" || record_status=$?
RECORD_PID=
if [ "$record_status" -ne 0 ]; then
    printf 'Recorder failed; inspect %s\n' "$RUN/recording.log" >&2
    exit 1
fi
scene_status=0
wait "$SCENE_PID" || scene_status=$?
SCENE_PID=
if [ "$scene_status" -ne 0 ]; then
    printf 'Scene failed; inspect %s\n' "$RUN/scene.log" >&2
    exit 1
fi
printf 'Capture finished; verify logs, CFR and visible IDs separately: %s\n' "$RUN"
