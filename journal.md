# Developer journal

This journal summarizes the project chronologically. It links to the technical
reports where complete measurements, configuration details and caveats remain
documented. Private recordings, logs, screenshots and game files are not
published here.

## 2026-10-03 — Establishing the legacy target and CFR foundation

The repository began with the Snow Leopard 10.6.8 MacBook Pro as the required
runtime target and x86_64/i386 as the initial Intel architectures. The first
public-API feasibility work established CGL/CoreGraphics capture options,
software x264 as the verified H.264 path, and CFR as a hard recording/export
invariant. Tiger, Leopard and PPC remained future feasibility work rather
than assumed support.

The initial controlled live-CFR qualification established the need to verify
visible source-frame IDs in addition to output cadence. Early frame counts
and static pixel comparisons were not enough to show that a live drawable was
being refreshed.

**Evidence:** [architecture](docs/architecture.md),
[frame-rate policy](docs/framerate.md), and the
[target-results record](docs/target-results.md).

## 2026-10-03 — Live-source correction and bounded capture

The first fast FBO experiment returned correct static pixels but a frozen
desktop. A visible moving-scene counter exposed stale content; those runs were
disqualified. Refreshing the shared legacy CGL drawable for every acquisition
restored live content. The implementation then separated BGRA capture from
conversion/encoding/writing, retained five preallocated frames and a queue
limit of two, and distinguished acquisition loss from CFR retiming.

A controlled scene later completed 3600 native-rate frames with consecutive
visible IDs and no pipeline loss. Integer-60 output remained a separate CFR
grid with explicitly counted repeats. This qualified a controlled desktop
animation, not all games or fullscreen capture.

**Evidence:** [live-source and qualification details](docs/target-results.md)
and [CFR semantics](docs/framerate.md).

## 2026-10-04 — Optional GL paths and raw-output limits

GL state reuse, framebuffer blit and linear PBO-to-CPU copying were added as
opt-in comparisons while the `gl-fbo` reference remained in place. Serial
tests showed small, mixed short-run differences and some source-ID failures;
no experimental backend was promoted to the default. A fast-looking capture
path was not considered successful without live content checks.

Raw BGRA and BGR24 MOV writing demonstrated the 25% payload reduction from
dropping alpha after capture. Short tests did not establish sustained disk
throughput or a long-duration raw recording mode. The raw path remained
bounded and capped.

**Evidence:** [GL comparisons and raw measurements](docs/target-results.md),
[usage and raw bandwidth](docs/usage.md).

## 2026-10-04 — CPU conversion and C-standard feasibility

The native converter retained scalar/SSE2 references and gained an opt-in
NASM VEX128 kernel with explicit AVX runtime gating and upper-state cleanup.
Target tests verified pixel equality, strides, tails and dirty-upper-state
behavior. A factored kernel measured faster in synthetic CPU-only tests, but
the gain could not be attributed to VEX encoding alone.

Exact-input caching reused existing conversion output only after full BGRA
equality, without allocating a second full-frame cache or growing queues.
Synthetic repetitions showed potential savings; moving gameplay benefit was
not established. Actual Clang 3.0/10.6 tests did not establish a useful C11
replacement or a `restrict` speedup, so C99/pthreads remained the supported
baseline.

**Evidence:** [CPU optimization results and target-language findings](docs/cpu-optimization.md).

## 2026-10-04 — Gameplay and diagnostic measurements

Several one-minute gameplay recordings were checked for complete decoding,
exact CFR timestamps, acquisition counts, cadence repeats and explicit loss
counters. Tiny render distance coincided with 59–60 FPS samples in one run;
later Normal gameplay returned to about 30 FPS. These were not controlled
converter-only comparisons, so no FPS change was attributed solely to VEX or
render distance.

Separate CPU/GPU samplers and recorder queue metrics were added with bounded
asynchronous CSV writing and host-clock timestamps. Measurements did not show
overall CPU saturation or persistent recorder queue loss in the reported
Normal run. Radeon registry counters were retained as driver-wide raw
statistics, not recast as per-process GPU utilization. Gracefully quitting the
game reclaimed substantial driver-wide VRAM, but no exact per-process ledger
or mux-related doubling was proven.

**Evidence:** [gameplay, queue, CPU/GPU and VRAM results](docs/target-results.md)
and [diagnostic interpretation](docs/diagnostics/README.md).

## 2026-10-04 — Presentation research and my current setup

A bounded public-API presentation probe compared swap/pacing modes and an
app-only coalesced-update setting. It did not establish a physical
tear-free-scanout improvement or justify changing system settings or recorder
defaults.

I subsequently observed no visible game tearing with my OptiFine
VSync configuration and chose to keep the current Normal, F11 fullscreen,
Smooth FPS off setup. This is my visual observation, not
as a laboratory scanout proof or evidence of a particular adaptive-VSync
implementation. Global Beam Sync and game settings are not changed
automatically.

**Evidence:** [presentation probe](probes/frame_pacing/README.md) and
[latest target observations](docs/target-results.md).

## 2026-10-08 — Publication-oriented documentation

The documentation has been reorganized into a short project landing page,
topic-focused architecture/build/usage references and this linked
chronological journal. Navigation is improved without deleting technical
evidence, caveats, failed experiments or reproducible build instructions.
GitHub-supported Markdown alerts are used for important status and safety
information.

I also separated my personal remote automation from the public tooling.
Local recording and diagnostics remain available as POSIX-shell launchers
using native C samplers; no Python installation is needed on Snow Leopard.
