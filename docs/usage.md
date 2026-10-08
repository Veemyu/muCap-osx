# Usage and recording guide

All commands below are prototype or diagnostic workflows, not a production
GUI. Build the relevant core/media tools first using the
[build guide](build.md). Output paths are exclusive-created: existing files
are never overwritten.

## CFR capture

Example bounded 1680x1050 H.264/MOV capture through the `gl-fbo` reference:

```sh
mkdir -p artifacts
./build/x86_64/tinyrec-media-probe capture --snapshot gl-fbo --pipeline 1 \
  --convert native --width 1680 --height 1050 --fps native \
  --frames 3600 --timeout 90 --output artifacts/my-capture.mov
```

Use `--fps native` or `--fps auto` for the display's fixed rational rate.
Use `--fps 60` for integer-60 CFR. The tested built-in display reports
`74375/1242` (59.883252818 Hz); integer 60 maps source images onto a separate
60/1 output grid and counts cadence repeats. It does not speed up playback or
change output to VFR.

The media probe's default capture mode is a serial throughput probe; file
recording requires `--pipeline 1`. The bounded H.264 pipeline uses five
preallocated BGRA frames and up to two queued frames. It reports deadline,
queue, stale-age, cadence-repeat and cadence-skip events separately. Frames
older than 100 ms or frames lost to overflow are not silently relabeled as
fresh captures.

The H.264 probe uses x264's `ultrafast` preset and baseline profile, two
threads by default, no lookahead or B-frames, and software encoding. Media
capture first obtains native BGRA pixels, then scales/letterboxes and converts
on the encoder worker. `native` is the target baseline BT.709 limited-range
I420 converter; VEX and cache variants are opt-in experiments. The test pattern
used by `encode` is deliberately easier to compress than gameplay.

## One-minute standalone recording on Snow Leopard

Run this on the target after syncing the repository:

```sh
sh scripts/record-1680x1050-60.sh
```

The script waits five seconds, then requests 3600 frames at 1680x1050,
integer-60 CFR, with a 90-second failure watchdog. MOV and log files are saved
in the checkout's `artifacts/` directory as
`mucap-1680x1050-60-YYYYMMDD-HHMMSS.mov` and `.log`. Names are timestamped;
collisions fail rather than overwrite. There is no audio capture and no
display/VSync setting change.

Optional arguments choose a comparison backend, CPU-copy mode and a label for
the already manually selected Beam Sync condition. The label does not change or
verify the system setting. An optional fourth argument selects the converter:

```sh
sh scripts/record-1680x1050-60.sh \
  gl-blit linear automatic native-vex
```

No arguments retain `gl-fbo`, row-flip, unknown Beam Sync label and the
baseline `native` converter. The [CPU experiments](cpu-optimization.md)
describe opt-in VEX/cache backends; no candidate is promoted by this script.

## Controlled moving-scene qualification

Use the optional floating test scene only when it is acceptable to open a
visible window on the target. It floats above ordinary game windows so that
the live image counter remains visible; do not launch it during normal play:

```sh
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk media scene
sh scripts/motion-record.sh UNIQUE-MOTION native
```

This local shell launcher waits for scene readiness, captures 600 frames and
stores the scene/recorder logs in an exclusive `artifacts/UNIQUE-MOTION/`
directory. It requires no Python on the target. After transferring the movie
to a modern host, check it there:

```sh
python3 tests/check_cfr.py artifacts/UNIQUE-MOTION/recording.mov \
  --frames 600 --motion --unique-motion
```

Review acquisition/loss counters in `recording.log` as well as the decoded
content. Native qualification rejects repeats and missing IDs. A covered or
invalid source counter fails qualification even when the movie has the
requested frame count. For integer-60 captures use `--complete-motion`
instead of `--unique-motion`; intentional cadence repeats are allowed, missing
source IDs are not.

## Gameplay recording and diagnostics

For my gameplay measurements, I collect CPU/core/process data separately from
capture. The public local launcher also accepts arbitrary target PIDs and does
not require a particular game or Java process:

```sh
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk media monitor gpu-monitor
sh scripts/diagnostic-record.sh UNIQUE-DIAGNOSTIC --baseline 15 --gpu
# Add --pid PROCESS_ID to include the application you want to measure.
```

The diagnostics collect CPU/core usage, selected/recorder process data and stock
`top` output. GPU monitoring is optional and must be explicitly built/enabled;
the driver counters are system-wide raw statistics, not GPU-utilization
percentages. Samples are timestamped before bounded asynchronous CSV writes.
Recorder queue metrics are buffered in memory and reported after capture.
CPU/GPU collectors sample at one-second intervals. Process CPU is reported
with one logical core as 100%, so a multithreaded process can exceed 100%;
aggregate per-core counters do not identify the exact core on which a process
ran. WindowServer task information is not available through the attempted
unprivileged process query and is collected separately with stock `top`.
Diagnostics do not install tools, alter scheduling/affinity or change routing.
See [graphics diagnostics](diagnostics/README.md) for units, interpretation,
paired-test controls and opt-in GPU monitoring commands.

Game tests are not automatically launched. Do not change game settings,
display timing, global Beam Sync or process priority as part of an unrelated
recording command. Measurements of output CFR, unique source content, game
frame time and tearing answer different questions.

The launcher records 60 seconds by default; `--seconds 1..60` limits a run,
`--baseline 1..30` adds a no-recorder baseline and repeated `--pid PID`
arguments select up to 15 application processes. Without target PIDs the
baseline measures the launcher and aggregate core load; recording adds the
recorder PID. Default WindowServer sampling can be deliberately omitted with
`--no-windowserver`. Logs, options, CSVs and the movie are kept in a newly
created `artifacts/NAME/` directory; an existing name fails.

The samplers start before capture; `options.txt` records the PID and nominal
one-second sampling lead. Their absolute native host timestamps, not row
numbers or file write times, align data. The recorder process initially waits
for a launch gate before exec; early CPU samples may cover that waiting shell.
Collector/recorder failures and the bounded supervisor watchdog fail the run.
Completion only indicates successful processes, not CFR/live-image
qualification. On a modern host, verify the default 3600-frame movie using
`tests/check_cfr.py --frames 3600` and review the recorder's loss counters.

## Raw MOV capture and modern-host export

Raw output is an experimental video-only path. It writes the main display with
CFR timestamps and a shared monotonic recording epoch:

```sh
# Short raw capture on Snow Leopard.
mkdir -p artifacts
./build/x86_64/tinyrec-media-probe raw --snapshot gl-fbo --pipeline 1 \
  --raw-format bgr24 --fps native --frames 120 \
  --output artifacts/my-raw.mov

# Transfer the file to the modern host using your preferred method, then:
sh scripts/export.sh artifacts/my-raw.mov artifacts/my-final.mp4 60
```

Export requires maintained FFmpeg 7+ on the modern host. Exporting at the
source's `native`/`auto` rate also requires `ffprobe`. It produces CFR,
preserves duration and keeps timestamps rather than duplicating frames to
reinterpret playback speed.

`--raw-format bgra` is the four-channel default. `--raw-format bgr24` removes
only alpha, preserving visible RGB bytes and reducing raw payload bandwidth
by 25%. Packing runs on the writer worker, not the GPU-capture worker.
Synthetic BGRA and RGB24 MOVs decoded bit-exactly for orientation and channel
order. The subsequent H.264 encode is intentionally lossy.

The diagnostic raw file path is capped at 1 GiB. At 1680x1050p60, raw BGRA
requires about 423 MB/s and 254 GB per ten minutes; RGB24 requires about
318 MB/s and 191 GB per ten minutes. Short write tests do not certify sustained
disk throughput. Earlier raw live-write rates are historical measurements,
not a current recording guarantee. A 50 GB budget for ten minutes therefore
requires compression or fewer pixels/frames. Raw output alone does not make a
slow capture API or storage device faster; a fast lossless intermediate and
faster/roomier storage remain research options.

The raw pipeline uses five preallocated frame buffers and at most two queued
frames. A raw command without `--pipeline 1` is a serial capture/write
benchmark without file output; `--output` can be omitted for a raw-to-RAM
capture benchmark. `raw-encode` generates synthetic input for container/color
tests without reading the display.

Normal output files are created exclusively, use owner-only permissions
(0600), and are `fsync`ed on normal completion. A timeout or abnormal
termination does not guarantee a finalized movie. Logs, CSVs, recordings and
other benchmark artifacts remain private ignored files; interpretation of
complete footage/content is a separate review step.

## Probe limitations and capture backends

- `capture` reads display/window pixels into memory and reports snapshot and
  materialization timing; it scales while preserving aspect ratio with
  letterboxing and writes no images. Window enumeration prints IDs, not titles
  or application names. A Quartz GUI session is required.
- An unreadable window may return transparent pixels. API success is not proof
  of correct game/window content. The `windows` compositor backend caused
  severe stalls (about 1.4 seconds/frame in an earlier test) and is not
  recommended.
- Compare requested resolution to the actual display mode: an 800x600 screen
  upscaled to 1920x1080 is not a native 1080p test. `late_frames` counts
  missed deadlines; changed pixels alone do not prove unique frames or
  tear-free capture.
- `gpu` measures synthetic FBO synchronous and double-buffered PBO readback;
  it does not capture another application's framebuffer. Mapping may block.
  Timings include waiting/copying and do not prove DMA or zero-copy.
- `compute` enumerates actual OpenCL GPU devices and compares a bounded
  16x16 block-SAD probe against scalar/SSE2 references. It is not integrated
  into x264 and is not a full motion search.
- `frontbuffer` is a read-only public CGL experiment; it does not call
  `CGDisplayCapture`, change display mode or draw to the screen. The newer
  `CGLSetFullScreenOnDisplay` returned error 10012 on the target; the verified
  legacy `CGLSetFullScreen` route works with a single-buffer context.
- `gl-fbo` refreshes the live drawable, copies to an owned FBO, then downloads
  through two PBOs. `gl-fbo-state` reuses draw state. `gl-blit` requires
  `GL_EXT_framebuffer_blit` and fails explicitly if unavailable.
- `gl-texture` uses Apple's rectangle/shared/client-storage texture hints;
  correct pixels were observed, but no full-pipeline improvement was shown.
  `gl-pbo`, `gl-async` and `gl-triple` are comparative transfer experiments,
  not guaranteed faster paths.
- `--cpu-copy linear` preserves bottom-up PBO rows and converts orientation
  using negative stride. It performs a contiguous copy only for tight rows
  and row-copies padded data. The default is row-flip; linear mode requires
  pipeline H.264 PBO/FBO capture and is not zero-copy.
- `native` BGRA conversion is the target baseline: a BT.709 limited-range
  backend with scalar reference and runtime-selected SSE2 at matching native
  resolution. It handles padded/negative strides and centered 2x2 chroma.
  `--convert sws` selects the existing scaler; `native-vex` and cache variants
  are opt-in experiments. The tested target conversion measured about 3.5 ms
  versus 8.6 ms for the tested scaler path; this is not a promise of gameplay
  FPS.

Probe processes have a 30-second default timeout, adjustable with
`--timeout N`. Exit status 124 means timeout, not success; a timed-out movie is not
guaranteed finalized. Media capture rejects a snapshot taking over 500 ms
rather than repeating a severe stall. See [target results](target-results.md)
for historical measurements and their explicit qualification limits.
