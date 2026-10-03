#!/bin/sh
set -eu
if [ "$#" -lt 2 ] || [ "$#" -gt 3 ]; then
    echo "Usage: sh scripts/export.sh INPUT.mov NEW-OUTPUT.mp4 [native|auto|INTEGER-FPS]" >&2
    exit 2
fi
if ! command -v ffmpeg >/dev/null 2>&1; then
    echo "Export requires a maintained FFmpeg (7+) on the modern editor machine." >&2
    exit 1
fi
RATE=${3:-native}
case "$RATE" in
    native|auto)
        if ! command -v ffprobe >/dev/null 2>&1; then
            echo "Native CFR export requires ffprobe." >&2
            exit 1
        fi
        RATE=$(ffprobe -v error -select_streams v:0 \
            -show_entries stream=r_frame_rate -of default=nw=1:nk=1 "$1")
        case "$RATE" in
            ''|0/0|*[!0-9/]*)
                echo "No valid constant source rate found." >&2; exit 1 ;;
        esac
        ;;
    ''|*[!0-9]*|0)
        echo "Export rate must be native, auto or a positive integer." >&2
        exit 2 ;;
esac
printf '%s\n' "Export timing: CFR $RATE; durations are preserved, not reinterpreted."
exec ffmpeg -n -nostdin -hide_banner -loglevel warning -i "$1" \
    -map 0:v:0 -map '0:a?' \
    -vf "fps=$RATE:round=near:start_time=0,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p" \
    -c:v libx264 -preset fast -crf 18 -fps_mode cfr \
    -colorspace bt709 -color_range tv -c:a aac "$2"
