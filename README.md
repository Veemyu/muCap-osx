# muCap-osx

Early C99 implementation for Mac OS X 10.6.8: **live GPU-backed desktop
capture, constant-frame-rate H.264/MOV recording and a bounded raw-MOV prototype**.
It is not yet the complete audio/video recorder. H.264 encoding remains
software-based; GPU capture is not a hardware-H.264 claim.

Primary target: MacBookPro8,2, Sandy Bridge i7, Radeon HD 6750M / Intel HD 3000.
The 10.6 SDK and Xcode 4.2 are used on the target. Both x86_64 and i386 are built.
PPC, Tiger and Leopard are not yet supported.

## Qualified native-resolution path

```sh
sh scripts/remote.sh media capture --snapshot gl-fbo --pipeline 1 \
  --convert native --width 1680 --height 1050 --fps native \
  --frames 1800 --timeout 60 --output artifacts/my-capture.mov
```

Use `--fps native` / `--fps auto` for the fixed rational display rate, or
`--fps 60` for exact integer60 CFR. **All recording and export paths are CFR,
never VFR.** On this target the nominal60-Hz panel actually reports
`74375/1242` =59.883252818 Hz. Capture follows that rate when outputFPS is higher;
integer60 output resamples onto its own constant grid and counts repeats.
It does not reinterpret timestamps or speed up the recording.

The verified native-CFR run recorded3600/3600 live frames over about one minute,
with zero deadline/queue/age drops and zero retiming repeats. The decoded
controlled scene counter advanced through3600 consecutive IDs, with no duplicates
or missing IDs. Capture-to-buffered-movie-write p95 was about29 ms.
This qualifies the controlled Quartz/Cocoa animation, **not all games or GPU
switching**. Audio and a UI are not implemented yet.

For Quartz Debug Beam Sync controls, OpenGL Driver Monitor setup and
benchmark interpretation, see [graphics diagnostics](docs/diagnostics/README.md).
For opt-in AVX1 conversion, upper-state cleanup and bounded input caching,
see [CPU experiments](docs/cpu-optimization.md). The default remains unchanged.
The separate [owned present/pacing probe](probes/frame_pacing/README.md)
compares public CGL/CoreVideo and app-only coalescing controls; it does not
patch Minecraft or automatically change system settings.

## Build and run

```sh
make test
sh scripts/remote.sh sync
sh scripts/remote.sh build
sh scripts/remote.sh probe devices
sh scripts/remote.sh probe capture --frames 120 --fps 30
sh scripts/remote.sh probe gpu --frames 120
sh scripts/remote.sh probe compute --frames 30
```

To build the pinned encoder/muxer dependencies entirely in the private remote
workspace (no global installation):

```sh
sh scripts/remote.sh sync
sh scripts/remote.sh dependencies
sh scripts/remote.sh media-build
sh scripts/remote.sh media encode --frames 180 --output artifacts/example.mov
sh scripts/remote.sh media encode --width 1920 --height 1080 --fps 60 --frames 180
sh scripts/remote.sh media capture --frames 120 --paced 1
sh scripts/remote.sh media capture --frames 120 --pipeline 1
sh scripts/remote.sh probe frontbuffer --frames 120
sh scripts/remote.sh media capture --snapshot gl --frames 120 --pipeline 1
```

For the optional user-approved moving test window:

```sh
ssh TARGET_HOST 'cd muCap-osx && make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk scene'
python3 scripts/motion_test.py --fps native --frames 3600 --name native-motion
```

The supervisor waits for the scene to be ready and checks capture/drop logs,
CFR file cadence and visible frame IDs. Native qualification rejects repeats
and missing visible IDs. Only use this command when opening the test window
on the target is acceptable.

For a user-controlled one-minute Java/Minecraft gameplay recording with CPU
diagnostics:

```sh
ssh TARGET_HOST 'cd muCap-osx && make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk monitor'
python3 scripts/game_record.py UNIQUE-GAMEPLAY-NAME
```

For a standalone video-only minute without CPU telemetry, run locally on
Snow Leopard after syncing the scripts:

```sh
sh ~/muCap-osx/scripts/record-1680x1050-60.sh
```

It starts after five seconds and records H.264/MOV at 1680x1050, integer60 CFR,
limited to3600 output frames (60 seconds). Movies and logs are saved under
`~/muCap-osx/artifacts/` as `mucap-1680x1050-60-YYYYMMDD-HHMMSS.mov` / `.log`.
Existing files are not overwritten; a same-second filename collision fails
explicitly. The90-second watchdog is a failure ceiling, not the recording
duration. No display/VSync settings are changed and no audio is captured.
Optional comparison arguments preserve the same frame budget and timestamp
suffix, for example:

```sh
sh ~/muCap-osx/scripts/record-1680x1050-60.sh gl-blit linear automatic
```

The final argument only labels the user-selected Beam Sync condition.
For serial, repeatable controlled comparisons and gameplay telemetry with
backend selection, see the [diagnostic README](docs/diagnostics/README.md).

The CPU diagnostic recorder also starts after five seconds. Its telemetry samples once
per second: logical-core busy percentages from Mach counters; total CPU,
thread count, running threads and RSS for the discovered Java PIDs and recorder
PID from `libproc`; and a stock `top` log. Process CPU uses one logical core
as100%, so a multithreaded process can exceed100%. Logical-core totals include
all processes; they do **not** identify which core Java or muCap ran on.
Threads migrate and exact per-process/core attribution is not claimed.

Logs, CSVs and recordings remain private ignored artifacts. The diagnostic
helper does not install tools, modify scheduling/affinity or change routing.
Full footage/content interpretation remains a separate review step.

## Raw capture, then compression

```sh
# Short native-resolution capture on Snow Leopard; no audio yet.
sh scripts/remote.sh media raw --snapshot gl-fbo --pipeline 1 --raw-format bgr24 --fps native --frames 120 --output artifacts/my-raw.mov

# Transfer your recording to the modern editor machine, then compress there.
rsync -az TARGET_HOST:muCap-osx/artifacts/my-raw.mov artifacts/
sh scripts/export.sh artifacts/my-raw.mov artifacts/my-final.mp4 60
```

Run the export on the modern machine with maintained FFmpeg 7+.
The raw prototype records the **main display**, with CFR timestamps and a
shared monotonic recording epoch. Capture and file writing are separate
workers, with five preallocated frame buffers and at most two queued frames.
It reports deadline skips and queue/age drops; requesting 60 FPS is not a promise
that60 distinct gameplay frames are delivered. Missing source slots are held
on the fixed output grid and counted explicitly; CFR repeats do not prove
successful capture. The export script outputs only CFR, using the source's
fixed rate by default or a supplied integer rate. Duration is preserved.

`--raw-format bgra` (default) preserves all four byte channels.
`--raw-format bgr24` removes only alpha, preserving visible RGB bytes exactly
and reducing output bandwidth by 25%. Packing occurs on the writer worker,
not in the GPU-capture worker. Synthetic raw MOVs were decoded bit-exactly
for both formats. Post-compression to H.264 is intentionally lossy.

All output files are exclusive-create, owner-only (0600), and fsynced at normal
completion. **The current diagnostic raw output is limited to 1 GiB**, so these
commands are short capture experiments, not a ready ten-minute recording mode.
Raw 1680x1050p60 needs approximately 423 MB/s / 254 GB per ten minutes in BGRA,
or 318 MB/s / 191 GB in RGB24. Uncompressed storage does not solve insufficient
disk bandwidth; a future fast lossless intermediate may be preferable.
Earlier raw experiments were not live-qualified; their throughput numbers
must not be used as recording certification. Sustained raw disk throughput
and longer raw recordings remain unqualified.

`raw-encode` generates a synthetic raw movie for container/color testing without
reading the display. `raw` without `--pipeline 1` retains a serial capture/write
benchmark without file output for comparison. File recording requires
`--pipeline 1`. `--output` is optional when benchmarking raw capture
to RAM only; no file is written then.

All probes have a 30-second process timeout, adjustable with `--timeout N`.
Status 124 means timeout, not a successful benchmark. A timed-out movie lacks
guaranteed finalization. The media capture probe also rejects a snapshot that
takes over 500 ms instead of repeating severe stalls.

Remote commands use the existing SSH alias `TARGET_HOST` and the separate directory
`~/muCap-osx`. Sync does not delete remote files. No sudo, driver installation,
audio routing or display-mode change is performed.

`capture` reads display/window pixels into memory, scales them to the requested
output size and reports snapshot/materialization timings. It writes no images.
Window enumeration prints IDs only, not titles or application names. A Quartz
GUI session is required. An unreadable window can produce transparent pixels:
API success alone is not proof of correct window/game capture.

The current display mode must be compared with the requested size. An 800x600
screen upscaled to 1920x1080 is **not a native 1080p capture test**.
`late_frames` counts missed completion deadlines; sampled changed pixels are
not proof of distinct frames or absence of tearing. These probes are finite
benchmarks and not the future recorder's bounded/drop-aware pipeline.

`gpu` measures **synthetic FBO** synchronous and double-buffered PBO readback.
It does not read another application's framebuffer. PBO mapping may block;
reported timings include waiting/copying, not proof of DMA or zero-copy.

`compute` enumerates actual OpenCL GPU devices only and compares batched
16x16 block SAD for nine displacement candidates against scalar and SSE2 C
references. Transfers and kernel-only timings are separate. No GPU is silently replaced
by an OpenCL CPU device. This is a bounded encoder research probe, not an x264
integration or full H.264 encoder; neither reference represents all of x264.

`frontbuffer` attempts a read-only public CGL fullscreen drawable and compares
pixels against an independent CoreGraphics reference. It never calls
`CGDisplayCapture`, draws to the screen or changes the display mode.
The historical `CGLSetFullScreen` call works on this target with a single-buffer
context, whereas `CGLSetFullScreenOnDisplay` returned error 10012.
The verified legacy path is available through **`--snapshot gl`**. Its shared
drawable must be refreshed before each read/copy; otherwise the desktop can
freeze even though the API succeeds. Recording with
`--refresh-drawable 0` is rejected.
OpenGL row orientation is corrected; picture planes and strides are aligned
before software conversion/encoding.

`frontbuffer --texture 1` / `--snapshot gl-texture` additionally test Apple's
rectangle/client-storage/shared-texture path. It returned correct pixels but
did not improve the full encoding pipeline in current measurements. It is
single-buffered and not a claim of true zero-copy or overlapping DMA. Missing
extensions fail explicitly rather than silently selecting another backend.
The optimized `--snapshot gl-fbo` path refreshes the drawable, copies the real
desktop inside the GPU to an owned offscreen framebuffer, and uses two PBOs
for overlapped download. It does not draw to the physical display.
`--snapshot gl-fbo-state` is an opt-in comparison backend with the same
capture/copy/PBO chain and reusable constant draw state. `gl-fbo` remains
the reference; no default changes or gameplay improvement are implied.
`--snapshot gl-blit` is a separate direct frontbuffer-to-FBO experiment,
requiring `GL_EXT_framebuffer_blit`. Unsupported or failed blits report an
error, never a silently selected fallback backend.
`--cpu-copy linear` preserves bottom-up rows during the PBO-to-owned-CPU
copy and corrects orientation through negative-stride conversion on the
encoder worker. It uses a contiguous copy only for tightly packed buffers;
padding uses row copies. The default is `--cpu-copy row-flip`. Linear mode
requires pipeline H.264 PBO/FBO capture; it is not a zero-copy claim.
`gl-pbo`, `gl-async` and `gl-triple` retain comparative transfer experiments;
not every theoretical asynchronous path is fast on this driver.
The GL paths remain experimental until exclusive-fullscreen gameplay, renderer
switches and long runs have been qualified.

The media probe uses x264 ultrafast/baseline, two threads, no lookahead/B-frames,
and software encoding. Output files are created exclusively: existing files
are **never overwritten**. MOV/MP4 muxing is via reduced FFmpeg libraries,
with BT.709 limited-range I420. The synthetic moving pattern is deliberately
simple and not a gameplay workload.

Media `capture` obtains native BGRA pixels before SIMD scaling/conversion,
preserving aspect ratio with letterboxing. Its default baseline is
`--snapshot display`. Use `gl-fbo` for the qualified target path. The experimental
`--snapshot windows` all-window compositor path
caused severe materialization stalls on this driver and is **not recommended**.
Its snapshot API returning quickly does not imply pixels are ready.

The H.264 serial mode is a throughput probe only; file recording requires the
bounded pipeline. `--pipeline 1` uses five BGRA pool frames, at most two queued
frames, mutex-protected ownership and bounded FIFO processing. Frames older
than100 ms or overflowed frames are counted, not silently disguised as new
capture frames. CFR repeats and cadence skips are reported separately.

BGRA conversion happens on the encoder worker, not on the capture worker.
`--convert sws` uses the existing scaler; `--convert native` uses our small
BT.709 limited-range backend at matching native resolution. It has a scalar
reference and runtime-selected SSE2, handles padded/negative strides and uses
centered2x2 chroma. The target converter measured about3.5 ms versus8.6 ms for
the tested library path. There is no unconditional AVX requirement: libraries
and the native backend use CPU/OS feature detection. This specific Snow Leopard
kernel reports usable AVX; older CPUs/OSes need not.

Native x86_64 and i386 binaries and synthetic movies were exercised on the
actual target. See [measured limits and decision gate](docs/target-results.md).
The earlier static-image comparisons did not prove live capture. The latest
qualified path includes drawable refresh and a moving image-counter check.
Full gameplay,
disk, audio and long-run qualification remain open. System
audio will require a separately approved compatible loopback installation.

`dependencies.lock` and `dependencies.sha256` pin source revisions and archive
hashes. Source downloads and build products are ignored under `deps/`.
NASM 2.13.03 is used because 2.16.03 failed on Clang 3.0. FFmpeg 4.4.6 is a
legacy-toolchain compatibility candidate, not a modern general-purpose media
security baseline: this build has no network, demuxers, decoders or third-party
input handling. Do not extend its scope to processing untrusted media.
Distributions must include applicable dependency licenses, corresponding source
and build instructions, not just this repository's source.

Project code is GPL-2.0-or-later; see `COPYING`.
