#!/bin/sh
set -eu
if [ "$#" -ne 1 ]; then
    printf '%s\n' "Usage: sh scripts/compare-local.sh UNIQUE-NAME" >&2
    exit 2
fi
NAME=$1
case "$NAME" in ''|*[!a-zA-Z0-9_-]*) printf '%s\n' "Invalid comparison name." >&2; exit 2 ;; esac
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
ACTIVE=
interrupted()
{
    trap '' INT TERM
    if [ -n "$ACTIVE" ]; then
        kill -TERM "$ACTIVE" 2>/dev/null || :
        wait "$ACTIVE" 2>/dev/null || :
    fi
    printf '%s\n' "Comparison interrupted; no further scenes will start." >&2
    exit 143
}
trap interrupted INT TERM
failed=0
index=0
for variant in baseline state blit linear blit-linear blit-linear linear blit state baseline; do
    index=$((index + 1))
    backend=gl-fbo
    copy=row-flip
    case "$variant" in
        state) backend=gl-fbo-state ;;
        blit) backend=gl-blit ;;
        linear) copy=linear ;;
        blit-linear) backend=gl-blit; copy=linear ;;
    esac
    printf 'Finite comparison %s/10: %s\n' "$index" "$variant"
    sh "$ROOT/scripts/motion-record.sh" "$NAME-$index-$variant" native "$backend" "$copy" &
    ACTIVE=$!
    status=0
    wait "$ACTIVE" || status=$?
    ACTIVE=
    if [ "$status" -ne 0 ]; then
        printf 'FAILED capture: %s-%s-%s\n' "$NAME" "$index" "$variant" >&2
        failed=1
    fi
done
printf '%s\n' "Series ended. Successful launches are not strict source-ID qualification; verify every run."
exit "$failed"
