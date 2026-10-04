#!/bin/sh
set -eu
umask 077

if [ "$#" -gt 3 ]; then
    printf '%s\n' "Usage: $0 [gl-fbo|gl-fbo-state|gl-blit] [row-flip|linear] [unknown|automatic|disabled|force]" >&2
    exit 2
fi
BACKEND=${1:-gl-fbo}
COPY=${2:-row-flip}
BEAM=${3:-unknown}
case "$BACKEND" in
    gl-fbo|gl-fbo-state|gl-blit) ;;
    *) printf 'Invalid backend: %s\n' "$BACKEND" >&2; exit 2 ;;
esac
case "$COPY" in
    row-flip|linear) ;;
    *) printf 'Invalid CPU copy mode: %s\n' "$COPY" >&2; exit 2 ;;
esac
case "$BEAM" in
    unknown|automatic|disabled|force) ;;
    *) printf 'Invalid Beam Sync label: %s\n' "$BEAM" >&2; exit 2 ;;
esac

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
RECORDER="$ROOT/build/x86_64/tinyrec-media-probe"
if [ ! -x "$RECORDER" ]; then
    printf 'Recorder executable missing: %s\n' "$RECORDER" >&2
    exit 1
fi

mkdir -p "$ROOT/artifacts"
STAMP=$(date '+%Y%m%d-%H%M%S')
OUTPUT="$ROOT/artifacts/mucap-1680x1050-60-${STAMP}.mov"
LOG="$ROOT/artifacts/mucap-1680x1050-60-${STAMP}.log"
set -C
: > "$LOG"
printf 'benchmark_backend=%s cpu_copy=%s beam_sync=%s beam_sync_verification=user-reported\nrecorder_md5=' \
    "$BACKEND" "$COPY" "$BEAM" >> "$LOG"
md5 -q "$RECORDER" >> "$LOG"

printf 'Starting in 5 seconds: 1680x1050, 60 FPS CFR, 60 seconds, no audio.\nMovie: %s\nLog: %s\n' \
    "$OUTPUT" "$LOG"
sleep 5

if "$RECORDER" capture --snapshot "$BACKEND" --refresh-drawable 1 \
    --pipeline 1 --convert native --width 1680 --height 1050 \
    --fps 60 --frames 3600 --threads 2 --timeout 90 \
    --cpu-copy "$COPY" \
    --output "$OUTPUT" >> "$LOG" 2>&1; then
    printf 'Recording finished.\nMovie: %s\nLog: %s\n' "$OUTPUT" "$LOG"
else
    STATUS=$?
    printf 'Recording failed (exit %s). See %s\n' "$STATUS" "$LOG" >&2
    cat "$LOG" >&2
    exit "$STATUS"
fi
