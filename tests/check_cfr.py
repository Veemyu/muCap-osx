#!/usr/bin/env python3
"""Check CFR cadence, count and the controlled scene's visible frame counter."""
import argparse
import json
import subprocess
from fractions import Fraction

parser = argparse.ArgumentParser()
parser.add_argument("movie")
parser.add_argument("--frames", type=int, required=True)
parser.add_argument("--motion", action="store_true")
parser.add_argument("--unique-motion", action="store_true")
parser.add_argument("--complete-motion", action="store_true")
args = parser.parse_args()

metadata = json.loads(subprocess.check_output([
    "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_frames",
    "-show_streams", "-show_entries",
    "stream=width,height,avg_frame_rate,r_frame_rate,time_base:frame=best_effort_timestamp",
    "-of", "json", args.movie,
]))
stream = metadata["streams"][0]
rate = Fraction(stream["r_frame_rate"])
average = Fraction(stream["avg_frame_rate"])
timebase = Fraction(stream["time_base"])
timestamps = [int(frame["best_effort_timestamp"]) for frame in metadata["frames"]]
if len(timestamps) != args.frames:
    raise SystemExit(f"Frame count mismatch: {len(timestamps)} != {args.frames}")
expected_step = Fraction(1, 1) / rate / timebase
if average != rate or any(
    abs(Fraction(b - a) - expected_step) > 1
    for a, b in zip(timestamps, timestamps[1:])
):
    raise SystemExit("Nonconstant cadence or inconsistent frame rate")
print(f"CFR: {len(timestamps)} frames, {rate}, {stream['width']}x{stream['height']}")

if args.motion or args.unique_motion or args.complete_motion:
    decoded = subprocess.check_output([
        "ffmpeg", "-v", "error", "-i", args.movie, "-vf", "crop=480:32:0:60,format=gray",
        "-fps_mode", "passthrough", "-f", "rawvideo", "-",
    ])
    frame_bytes = 480 * 32
    if len(decoded) != len(timestamps) * frame_bytes:
        raise SystemExit("Decoded motion-counter frame count mismatch")
    counters = []
    for frame in range(len(timestamps)):
        base = frame * frame_bytes
        value = 0
        for bit in range(16):
            x, y = 28 + bit * 28, 16
            total = sum(
                decoded[base + (y + dy) * 480 + x + dx]
                for dy in (-1, 0, 1) for dx in (-1, 0, 1)
            )
            if total > 9 * 128:
                value |= 1 << bit
        counters.append(value)
    duplicates = sum(b == a for a, b in zip(counters, counters[1:]))
    backward = sum(b < a for a, b in zip(counters, counters[1:]))
    jumps = sum(max(0, b - a - 1) for a, b in zip(counters, counters[1:]))
    print(f"Scene counter: first={counters[0]} last={counters[-1]} "
          f"repeated_visible_ids={duplicates} unobserved_scene_ids={jumps} "
          f"backward_ids={backward}")
    if backward or counters[-1] <= counters[0]:
        raise SystemExit("Invalid or static visible scene counter")
    if args.unique_motion and (duplicates or jumps):
        raise SystemExit("Controlled native scene has repeated or missing visible frame IDs")
    if args.complete_motion and jumps:
        raise SystemExit("Controlled scene has unobserved visible frame IDs")
