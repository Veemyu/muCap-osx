# First target measurements

**Current result supersedes the early prototypes below:** a live native-CFR
1680x1050 H.264 run completed3600/3600 acquisitions/frames over about one minute,
zero deadline/queue/age drops, zero CFR repeats and a decoded scene counter with
3600 consecutive IDs. Capture-to-buffered-write p95 was about29 ms.
All current recording/export paths are CFR; historical VFR probes are obsolete.
See [framerate policy and OBS research](framerate.md).

These are initial feasibility measurements, not a performance certification.
No real gameplay, 30-minute A/V recording or automatic GPU switching test has
been qualified. No display modes, drivers, audio routes or system services
were changed.

## Verified environment

- Mac OS X 10.6.8, build 10K549, MacBookPro8,2.
- Core i7-2675QM, eight logical CPUs, 8 GiB RAM.
- Xcode 4.2 / Apple Clang 3.0, native `/Developer/SDKs/MacOSX10.6.sdk`.
- Active Radeon HD 6750M, 512 MiB; Intel HD 3000 also enumerated by the OS.
- Display restored by the user to 1680x1050 at 60 Hz. Initial inventory had
  800x600; measurements below use the restored native resolution.
- OpenGL renderer: ATI Radeon HD 6750M, OpenGL 2.1 ATI-1.6.38.
- OpenCL exposed **one GPU: the Radeon**. The HD 3000 was not exposed as an
  OpenCL GPU in this configuration. This says nothing about private Quick Sync
  access and does not establish a public hardware-encoding path.

Both x86_64 and i386 builds use the target SDK and run on the target.
Encoder/muxer libraries are statically linked; no modern external dylib is
required. SSE2 is explicitly enabled for the i386 Intel build.

## Gameplay and Beam Sync observations

Three recent user gameplay clips each fully decoded as1680x1050,3600 frames,
exact60/1 CFR and60 seconds. Logs show3593 acquisitions, zero deadline or
queue/age losses and seven explicit cadence repeats. This does not qualify
60 distinct gameplay images or low gameplay impact.

A larger-window night clip visibly reported30 game FPS. A later recording
with Quartz Debug's Disable Beam Sync selected showed sampled game readings
of73,65,66 and70 FPS. Capture p95 remained about2.20 ms and conversion
about3.55 ms; capture-to-buffered-write p95 was39.88 ms. The game/scene and
encoding workload differ, so this is **not** a controlled causal A/B test.
The selected UI state is visible, but compositor enforcement is not
independently measured. Tearing-free capture is not established.

The display/capture clock remains59.883252818 Hz regardless of a higher
game-render FPS reading. No script changes global Beam Sync. See the
[diagnostic README](diagnostics/README.md) for the installed Quartz Debug
and OpenGL Driver Monitor tools, units, setup and manual restore procedure.

## First opt-in GL/copy comparison under Automatic Beam Sync

After the user reported severe tearing with Disable, the user manually
restored Automatic. No code changed global Beam Sync. Five coexisting
variants were compared serially, twice each, with reversed order in the
second round:1680x1050,600 native-CFR frames per run, identical encoder
settings and the floating controlled scene.

Values below are the median of the two **per-run** measurements, including
failed scene-counter runs; failures are not filtered out to favor a backend.

| Variant | Capture CPU mean, ms | CPU buffer-copy mean, ms | Buffered-write latency p95, ms | Strict live-ID passes |
| --- | --- | --- | --- | --- |
| `gl-fbo`, row-flip reference | 1.918 | 1.230 | 29.818 | 1/2 |
| `gl-fbo-state`, row-flip | 1.907 | 1.237 | 29.320 | 1/2 |
| `gl-blit`, row-flip | 2.089 | 1.426 | 29.906 | 2/2 |
| `gl-fbo`, linear | 2.026 | 1.334 | 29.741 | 1/2 |
| `gl-blit`, linear | 1.855 | 1.194 | 29.447 | 2/2 |

All ten runs acquired/encoded600 frames with zero logged deadline/queue/age
losses, zero CFR repeats and zero cadence skips. Three runs nevertheless
had **one unobserved visible scene ID** each: reference round1, linear
round1 and reused-state round2. The strict gate correctly failed the
overall suite. Those runs also reported a scene-clock skip during the
longer source lifetime, but its timing relative to capture is not established;
do not assign the cause to the source timer or recorder without more evidence.

Both blit configurations passed the short live-ID check twice. Combined
blit/linear had about0.063 ms less capture CPU work than the reference
(roughly3.3%); this is a **small provisional result**, not a statistically
established gain or a cure for Minecraft's VSync halving. Isolated blit and
linear had variable CPU-copy cost and no demonstrated overall win.
CPU copy/draw submission fell from about0.042 to0.024 ms with blit, but these
are CPU call timings, not GPU execution measurements.

All variants compile with the native10.6 SDK for x86_64 and i386. Static
owned-scene blit checks on both architectures matched the flipped
CoreGraphics RGB reference exactly; moving gameplay is not a valid exact
snapshot reference because the two acquisitions happen at different times.
Converter tests additionally compare equivalent positive/negative-stride
logical images. The default recorder/script still uses the reference.

No promotion yet: one-minute integer60 regression, repeated gameplay with
the same scene/settings and a no-recorder frame-time baseline, and the
long-run gates remain outstanding. The comparison series has ended.

## Candidate gameplay minute and CPU follow-up

The requested standalone `gl-blit linear automatic` minute was executed
once by the designated recording agent. It fully decoded as1680x1050,
3600 frames, exact60/1 CFR,60 seconds. Logs:3593 captures, seven cadence
repeats, zero deadline/queue/age losses. Capture mean/p95 was1.962/2.146 ms,
conversion3.478/3.593 ms, combined worker10.088/12.663 ms and buffered
latency p95/p9939.823/48.425 ms.

F3 samples remained about29-30 game FPS with title bar/Dock visible.
The file's60-FPS cadence is not60-FPS gameplay; no improvement of the
Automatic Beam Sync game cadence is demonstrated. The Beam Sync label is
user-reported, not a getter verification. Sparse sampled frames do not
establish tearing-free capture. No CPU candidate was enabled in this movie.

Subsequent CPU-only tests, with no competing recording, validate an opt-in
NASM VEX128 kernel and bounded exact-input caching. See
[CPU results and toolchain limitations](cpu-optimization.md). No CPU/GPU
experimental backend was promoted to default.

## Native-VEX gameplay minute with Tiny render distance

A subsequent requested minute used `gl-blit linear automatic native-vex`,
with caching disabled. The user set Minecraft Render Distance to **Tiny**,
keeping1680x1050 capture and a maximized windowed game.

Full decode and exact PTS checks passed:3600 frames,60.000 seconds,
60/1 CFR, timebase1/15360 and every PTS increment256. All3593 native
capture slots were acquired/used; zero deadline/queue/age losses and seven
expected cadence repeats. Conversion mean/p95 was2.878/2.944 ms, capture
1.887/1.989 ms, combined worker10.260/12.952 ms, buffered latency
p95/p9935.996/46.236 ms. The movie size is274,480,801 bytes.

F3 samples at0/10/20/30/40/50 seconds show59-60 game FPS. Quartz Debug
visibly has Automatic selected in the inspected frame. A gameplay-only
ROI at(1000,350),600x300, spatially scaled to200x100 without temporal
resampling, shows balanced neighboring changes: median strong/weak parity
ratio1.009 over60 active one-second windows, none above3. This supports
60-class motion rather than the earlier30-FPS alternating pattern, but
lossy decoded differences cannot prove every source image was unique.

This is not an isolated converter A/B: render distance and scene also
changed. The game-FPS increase must not be attributed solely to VEX.
The display/capture clock is still59.883252818 Hz, so exact integer60
output necessarily retains the seven counted cadence repeats; no claim
of3600 unique physical presentations or tearing-free capture is made.

## Normal CPU/GPU/queue diagnostic pass

The user identified the earlier mixed-distance clip as Tiny/Far/Normal
transitions followed by Short, stable near60 FPS after about32 seconds.
It must not be averaged as a single fixed-setting performance profile.

For the next authorized Normal run, a15-second no-recorder CPU/GPU baseline
preceded one minute of `gl-blit linear automatic native-vex`. The minute
fully decoded with3600 integer60 CFR frames,3593 acquisitions, seven
cadence repeats and zero recorder losses; F3 samples show30 game FPS.
Separate no-recorder screenshots before/after show60 FPS, but scene,
weather and time-of-day evolve, so these are not exact repeated-frame A/Bs.

| Measurement | No-recorder baseline | Recording |
| --- | --- | --- |
| Active Java CPU,100%=one logical core | 49.0% | 35.0% |
| Recorder CPU | absent | 118.3% |
| WindowServer CPU, stock top | 5.48% | 3.48% |
| Aggregate mean logical-core busy | 0.63 core-equivalents | 1.71 core-equivalents |
| Active Java RSS | 1074.4 MiB | 1074.7 MiB |
| Recorder RSS | absent | 85.3 MiB |
| Radeon free VRAM, raw registry | 99.3 MiB | 90.1 MiB |
| Texture page-out bytes per driver sample | 0 | 0 |

No general CPU saturation or obvious VRAM exhaustion is shown. CPU readings
cannot exclude short single-thread/cache-contention stalls or attribute a
process to a particular logical core.

Recorder queue high-water reached2, but no evictions, unavailable pool
slots or stale-age drops occurred. Publish-to-dequeue wait p50/p95/p99 was
0.021/0.062/3.231 ms; source age at dequeue p95 was18.940 ms, including
the existing asynchronous PBO stage. Conversion mean2.848 ms; buffered
output latency p9534.052 ms. This does not look like persistent encoder
backpressure causing the30-FPS game cadence.

GPU registry samples expose driver-wide wait/transfer/memory counters,
not reliable per-process GPU utilization. Hardware-wait raw means were
108.3 million versus82.7 million in the driver's sample units. The driver's
sample period and competing Driver Monitor reads are not independently
established: do not turn those values into utilization percentages or infer
that GPU contention necessarily decreased. Submit/read stamps changed on
every collected interval, so the values are not a frozen registry snapshot.

CPU/GPU collectors returned15 baseline and60 recording samples, no missed
slots, overruns or error logs. Maximum sample lateness was0.199 ms CPU and
1.163 ms GPU; recording sampling-phase offset averaged2.40 ms, maximum2.87.
Mach host timestamps preserve alignment independently of writer delay.
CSV writing uses separate bounded writer threads; no live diagnostic I/O
was placed in the recorder capture loop. WindowServer's libproc task-info
is denied and was measured with unprivileged stock top instead.

Short unprivileged stack samples support further GL synchronization research:
Minecraft's render thread often sits in `glFinish -> ATI driver -> IOKit ->
mach_msg_trap`. There were60/179 such samples without capture and77/178
during a brief no-file capture. These small, different-scene samples are
not a precise frame-time or causal proof. The recorder capture thread spent
168/192 sampled stacks in deadline waiting. No private API, priority or
global Beam Sync change was made.

Next discriminating work: matched-scene capture-only versus encode-only
ablation, followed by public display-phase/context-refresh experiments
while preserving live image checks. No automatic default promotion.

## VRAM after graceful game shutdown

After the user saved/quit Minecraft normally, the Radeon registry reported
489,238,528 free bytes, about466.6 MiB. Relative to the earlier no-recorder
game-open baseline of99.3 MiB free, about367.2 MiB was reclaimed; with a
nominal512 MiB card, remaining system-wide use is about45.4 MiB.

Thus the game's resources make a substantial contribution to the observed
400-450 MiB total, but these remain driver-wide, time-separated measurements,
not a precise per-process allocation ledger. Recording previously reduced
free VRAM by about9.3 MiB, not hundreds of MiB. No doubled Radeon allocation
from GPU muxing is demonstrated. The integrated GPU has separate/shared
memory accounting and cannot be summed into the Radeon512-MiB budget.
One1680x1050 RGBA image is about6.73 MiB; renderbuffers/depth/mipmaps/chunk
geometry and WindowServer resources also count. PBO residency is driver-
dependent; x264/I420 buffers here are CPU RAM, not fixed GPU VRAM allocations.

Relevant saved graphics preferences were read without modification:
`ofSmoothFps=true`, `ofLoadFar=false`, `ofPreloadedChunks=0`, mipmaps0.
Smooth FPS is therefore a concrete manual-setting ablation candidate,
consistent with the glFinish stacks but not yet proven to cause them.

## User-configured F11 fullscreen, Smooth FPS off

The next authorized run kept Normal but used F11 fullscreen, Smooth FPS off
and the user's OptiFine VSync/60 setting, with the same recorder
`gl-blit/linear/native-vex` flags. This changes two presentation conditions
from the earlier windowed/Smooth-FPS-on case, so it is not an isolated
setting A/B.

Full decode/CFR passed:3600 integer60 frames,3593 acquisitions, seven
cadence repeats, zero deadline/queue/age losses. The visible F3 samples
at5/55 seconds show57/58 FPS, not the former30 plateau; intermediate HUD
was hidden and does not supply continuous FPS evidence. No tearing-free
or every-source-frame-unique guarantee follows from sparse samples.
The public `CGDisplayIsCaptured` query afterwards reportedtrue while the
game's fullscreen state remained active; this is more than simply claiming
"maximized", but does not identify every compositor/scanout detail.

WindowServer stocktop mean was0.00% baseline and0.007% recording, versus
5.48/3.48% in the earlier windowed test. JavaCPU was43.85/49.11% of one
logical core; recorder146.32%. Aggregate recording core usage was about
2.12 core-equivalents, without overall saturation. Free RadeonVRAM
averaged150.7/148.1 MiB. Recording texture page-outs werezero; baseline
had one small196608-byte event.

Capture/convert/worker means were2.330/2.875/10.849 ms; buffered output
latency p95/p9942.257/48.616 ms. Queue p95/p996.152/12.778 ms increased,
but high-water stayed2 with no evictions or stale-age drops. PBO map-wait
p95 was4.171 ms, reflecting more occasional transfer/driver waiting than
the earlier30-FPS case, not an exceeded frame-loss gate.

All60 CPU/GPU samples arrived with no missed slots. One baseline GPU
hardware-wait value was unavailable and explicitly markedNA; that field
has14 valid baseline samples. Raw driver waits remain non-utilization
values, not normalized percentages. The recording had no further collector
error. Next attribution test must change only Smooth FPS or only the
fullscreen/windowed path while keeping the other setting fixed.

A further short, unprivileged no-recorder Java sample in this new
configuration contained no sampled `glFinish_Exec`/`gldFinish` path,
unlike the prior Smooth-FPS-on sample; it did contain buffer-swap/CGL flush
stacks. That strengthens Smooth FPS as a completion-wait candidate, but
absence in a two-second sample and the changed fullscreen path are not
proof of its exact implementation or the sole cause of the improvement.

The user subsequently reported no visible tearing in the game, no hard
drop to 30 FPS under the current OptiFine VSync setting, and chose to retain
this configuration. Record this as **user-observed display quality**,
not an independently instrumented scanout/movie-tearing proof or a verified
adaptive-VSync implementation. Global Beam Sync and recorder defaults
remain unchanged. No further benchmarks, game-setting changes or display
takeover tests will start automatically while this configuration is retained.

## Encoder and container

Synthetic moving-gradient input, 180 frames, x264 ultrafast/baseline, two
threads, CRF default, no lookahead/B-frames:

| Output | Encoder mean | Encoder p95 | Total throughput including synthetic fill/mux |
| --- | --- | --- | --- |
| 1280x720, nominal 30 FPS | 2.80 ms | 3.03 ms | 196.5 FPS |
| 1920x1080, nominal 60 FPS | 6.43 ms | 6.97 ms | 86.8 FPS |
| 1680x1050, nominal 60 FPS | 5.37 ms | 5.83 ms | 103.4 FPS |

The pattern is easy to compress: these numbers do not certify encoding of
complex gameplay at the same quality/bitrate. i386 also produced frames
successfully; its 720p probe measured 2.59 ms mean encode time.

Synthetic MOV (720p30) and MP4 (1080p60) files completely decoded on the modern
host, with exactly 180 frames and durations of 6 and 3 seconds respectively.
The 720p movie reports BT.709, limited range. Target QuickTime playback is
not yet qualified.

The first historical probe enabled x264 VFR input, which buffers by one frame
even with zero lookahead. That path has been removed: current encoding uses
CFR input, no frame reordering/lookahead and a fixed rational timebase.

## Capture is the present blocker

Initial paced CoreGraphics-only measurements:

| Path | Mean work | p95 work | Observed throughput |
| --- | --- | --- | --- |
| Snapshot + direct Quartz scale to 720p BGRA | 33.31 ms | 37.85 ms | 29.8 FPS |
| Snapshot + native 1680x1050 BGRA materialization | 19.85 ms | 22.32 ms | 48.9 FPS |

Neither establishes the required drop-free baseline, and neither includes
I420 conversion or encoding. In subsequent serial capture/convert/encode
probes, display capture settled around **20 FPS**, including the paced variant.
Native bitmap materialization avoids an expensive provider-copy route, but
did not resolve the end-to-end limit:

| 720p serial media stage | Mean | p95 |
| --- | --- | --- |
| Display snapshot | 36.35 ms | 37.11 ms |
| Native BGRA materialization | 3.84 ms | 4.16 ms |
| SIMD scaling/letterbox/I420 | 6.60 ms | 6.78 ms |
| x264 encode | 2.73 ms | 3.79 ms |

The variation between isolated and combined measurements needs further
investigation; it must not be presented as a single guaranteed platform limit.
Distinct frames, tearing and exclusive-fullscreen capture remain unverified.

A bounded two-worker prototype was subsequently measured with four preallocated
I420 frames, a two-frame queue, explicit ownership, deadline skipping and
timestamp-correlated VFR output (including the one-frame x264 delay):

| Nominal profile, 120 slots | Captured/encoded | Deadline skips | Throughput | Capture-to-output p95 |
| --- | --- | --- | --- | --- |
| 1280x720p30 | 87 / 87 | 33 | 21.53 FPS | 105.07 ms |
| 1680x1050p60 | 40 / 40 | 80 | 19.85 FPS | 109.50 ms |

No additional queue/age drops occurred in those runs. The i386 one-frame
start/finish case flushed its delayed frame with a matching timestamp.
This prototype discards compressed output: file writing and audio are not
part of these measurements. Parallelization alone did not pass the FPS
or <=100 ms p95-latency criteria.

`CGWindowListCreateImage` returned quickly, but materializing its 720p-test
snapshots sometimes took about **1.4 seconds/frame**. That finite comparison
lasted roughly 162 seconds; WindowServer was observed at 100% during it and
returned to idle afterward without restarting any service. This backend is
rejected for the initial recorder. Process timeouts and a per-frame stall
limit were added before further use.

Read-only `CGLSetFullScreenOnDisplay` failed with CGL error 10012 on this driver.
That initial negative result was **not** the end of public GL capture: the
historical `CGLSetFullScreen` API works, as documented in the update below.
No exclusive `CGDisplayCapture` workaround was attempted.

## GPU transfers and hybrid research

Synthetic own-FBO readback at 1680x1050: synchronous readback p50 2.33 ms;
double-buffered PBO plus CPU copy p50 6.21 ms. This does not prove Desktop
capture, asynchronous DMA, cross-GPU sharing or a benefit in the real pipeline.

Nine-candidate, 16x16 SAD probe at 1680x1050:

| Method | Mean |
| --- | --- |
| Scalar correctness reference, first run | 45.0 ms |
| SSE2 implementation, later matched comparison | 4.08 ms |
| Radeon kernel only, later comparison | 2.96 ms |
| Radeon including uploads/readback, later comparison | 15.42 ms |

An earlier GPU run measured 5.63 ms including transfers, illustrating
driver/scheduling sensitivity. Both GPU and SSE2 results exactly matched
the scalar reference, including a separate odd-sized 31x29 i386 boundary test.

The optimized CPU comparison overturns a misleading scalar-only speedup:
the tested GPU offload has **no demonstrated overall advantage** over SSE2.
This bounded candidate is not being integrated into x264. It is also not a
full encoder movement search: x264 reference reconstruction, costs, ratecontrol
and mode decisions are not part of the microbenchmark.

## Historical API correction and raw-recording update

The user's ScreenFlow comparison led to rechecking historical capture sources
rather than treating our CoreGraphics measurements as a hardware ceiling.
The [2007 Apple sample mirrored here](https://github.com/moksamedia/Screen-Capture)
uses the old fullscreen binding, a single-buffer context and rectangle/client-
storage texture fetching. Our C implementation does not bundle that sample.

With the public, deprecated `CGLSetFullScreen` call, the Radeon shared front
buffer returned the real desktop: RGB mean absolute error was **0.000** against
the independent CoreGraphics image after vertical flipping. Native readback
measured about **81 FPS**. The newer `CGLSetFullScreenOnDisplay` still failed
even after single-buffer/current-context correction; it was not equivalent for
this use on this target.

The common GL backend uses aligned BGRA storage, checks geometry changes and
never takes exclusive display ownership or draws to the screen. I420 allocation
was also corrected to align all planes/strides, not just the allocation base.
The explicit `--snapshot gl-texture` variant uses Apple rectangle/shared/client-
storage texture hints and returns correct pixels, but its single-buffered
copy/flush/get sequence did not improve the full I420 pipeline. No true
overlapping DMA or zero-copy claim is made.

| Updated short measurement | Result |
| --- | --- |
| GL + I420 + x264, 720p30 | 120/120 encoded, no deadline/queue drops, p95 latency 71.14 ms |
| GL + I420 + x264, 1680x1050p60 | 61/120 encoded, 59 deadline skips, about 29.88 FPS |
| Shared texture + I420 + x264, native p60 | About 29.53 FPS, no demonstrated improvement |
| GL raw BGRA to RAM, bounded pipeline | 120/120 completed, no drops, about 60 FPS, p95 latency 16.95 ms |
| Raw BGRA MOV, separate writer | 60 captured, 52 written, 8 queue/age drops, about 49.56 durable FPS |
| Raw RGB24 MOV, separate writer | 117/120 captured/written, 3 deadline skips, no queue drops, about 57.26 durable FPS |

Raw is now an actual bounded video-only MOV prototype with host-clock PTS,
four preallocated BGRA pool buffers and a two-frame queue. `bgr24` strips only
alpha on the writer worker, reducing storage bandwidth by 25% without changing
visible RGB bytes. Both BGRA and RGB24 synthetic MOVs decoded bit-exactly,
including orientation/channel order. Existing files are never overwritten,
permissions are 0600 and completion includes `fsync`.

All write experiments were deliberately short and capped at 1 GiB; small
write/flush measurements are not sustained disk certification. The raw workflow
supports post-compression on the modern editor machine through `scripts/export.sh`,
with passthrough timestamps rather than frame duplication. A synthetic
raw-to-H.264 conversion preserved all ten frames and the 0.333333-second duration.
A separate ten-frame fixture with a 100 ms presentation gap preserved that gap
and all frame timestamps through export, without duplicate frames.
No actual desktop pixels were sent to a web/research service.
The old passthrough/VFR export experiment is historical; current export is CFR only.

At native 60 FPS, BGRA needs 423 MB/s / 254 GB per ten minutes and RGB24 needs
318 MB/s / 191 GB. A 50 GB estimate for ten minutes therefore requires compression
or fewer pixels/frames, not plain native RGB. A fast lossless intermediate or
faster/roomier storage remains an option to investigate; raw alone does not
make a slow capture API or disk faster.

## Live-source correction and latest qualification

The first fast FBO experiment had correct static comparison pixels but a frozen
desktop drawable. A decoded moving-scene counter caught this: output cadence
and frame count alone had hidden stale content. Those runs are **disqualified**.

Refreshing the shared drawable before each read/copy with the existing public
legacy API fixes the live source. Disabling refresh is now rejected for
recordings. GPU copy to an owned offscreen FBO followed by overlapped PBO
download avoids the slow direct front-buffer CPU read without drawing to the
physical display.

The worker topology was also corrected: BGRA capture is separate from I420
conversion/encoding/writing; FIFO queues no longer discard young images
unconditionally. Five BGRA buffers, two queued frames, an explicit retained
last image and the100-ms age limit bound the CFR resampler. Actual acquisition
loss and output cadence repeats are different counters.

| Qualified controlled scene | Capture/output | Pipeline loss | Retiming | p95 buffered-write latency |
| --- | --- | --- | --- | --- |
| Native CFR74375/1242,~60s | 3600/3600 | 0 | 0 repeats/skips | 29.41 ms |
| Integer CFR60/1,30s | 1797/1800 | 0 | 4 repeats,1 endpoint cadence skip | 31.89 ms |

The native scene decoded IDs9 through3608 consecutively with no repeated,
unobserved or backward IDs. The integer30-second scene had four visible repeats,
no unobserved IDs and no backward IDs. A separate integer60-second run had
zero pipeline loss but exposed missed updates in the source animation itself;
its image-content result is not presented as a perfect native capture.

The native BT.709 converter is a bounded custom backend, not a rewritten encoder:
scalar reference plus runtime SSE2, centered2x2 chroma, padded/negative strides,
unaligned/tail tests and fixed matrix/range golden vectors. Measured conversion
fell from about8.6 ms in the tested library path to about3.5 ms. CPU detection
also showed usable AVX on this particular Sandy-Bridge Snow Leopard kernel;
AVX is not required or blindly enabled on other systems.

## Current architecture gate

**Native nominal60-Hz CFR H.264 demonstrated with live content and no capture
loss for one minute.** The exact panel rate is59.883252818, not60.000. Integer60
CFR is separately supported through explicit cadence resampling, not playback
speed changes or VFR.

These are controlled desktop runs, not proof of60 distinct frames of exclusive-
fullscreen gameplay. GPU switching, gameplay impact, long runs, target QuickTime
playback, audio/A/V sync and a production UI remain unqualified. The tested SAD
encoder offload still has no advantage over SSE2. Microphone/systemaudio and a
separate third-stage H.264 writer have not been implemented. Encoding and
buffered H.264 writing currently share one worker; both are measured explicitly.
