# Owned legacy present/pacing probe

This isolated C99/CoreVideo/AppKit/OpenGL experiment is not a Minecraft patch,
external JVM limiter or new recorder default. It never changes global Beam
Sync, priority, display mode or existing game state. Windowed only for now.
Save/quit a competing game normally before performance comparisons.

## Build and bounded launch on Snow Leopard

```sh
cd ~/muCap-osx
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk pacing-probe
./build/x86_64/frame-pacing.app/Contents/MacOS/frame-pacing \
  --seconds 3 --swap 1 --pacer swap
```

Escape/window-close requests stop. Each process also has a hard watchdog;
no endless test series. The640x400 owned window uses a dedicated rendering
NSThread, while the main AppKit thread handles events. CVDisplayLink callback
only publishes a host timestamp. Frame timings are preallocated and summaries
are written after drawing finishes, not in the render loop.

Two app bundles use byte-identical executables:

- `frame-pacing.app`: `CGDisableCoalescedUpdates=false`.
- `frame-pacing-no-coalescing.app`: documented per-app key set totrue.

Runtime logs show the actual mainBundle and key. A selected key proves
configuration visibility, not compositor enforcement or tearing freedom.
No original game/launcher/plist is modified.

## Controls

| Option | Meaning |
| --- | --- |
| `--seconds 1..30` | Bounded run; default10 |
| `--swap 0|1` | Set/query own context swap interval; default1 |
| `--pacer swap|native|60` | Swap-driven loop, native CV phase or free integer60 deadline |
| `--lead-us 0..16000` | Native-mode draw-start lead before predicted present; default15000 |
| `--phase-us 0..16000` | Offset of predicted native target; default0 |
| `--finish 0|1` | Explicit glFinish counterexperiment; default0 |
| `--mp-swaps 0..2` | 0 leaves MP engine off;1/2 explicitly enable/test its swap queue |
| `--work 0..64` | Additional owned-scene draw passes; not a calibrated GPU-time load |

Native mode waits for a **draw-start deadline before** the predicted refresh,
not for vblank followed by rendering plus another swap wait. An insufficient
lead or a free timer combined with blocking swap can still miss deadlines;
these modes are experiments, not guaranteed solutions.

`src/pacing.c` uses rational absolute offsets, including74375/1242 for this
panel, rather than accumulating integer60 periods. Portable tests cover
native/integer rates, late anchors, bounds and drift. The default recorder
host pacing/output cadence is unchanged.

The scene has draw-sequence IDs at four heights and a moving edge. GL-submit,
wake and swap-return wall times are **not** physical scanout timestamps.
182 swap returns in a short three-second run can include startup/queued frames;
do not call that182 unique physical presentations. Metrics have a fixed8192
frame cap; hitting it fails instead of overrunning or silently shortening a test.

## Initial smoke results, not qualification

Actual10.6 SDK builds succeeded on x86_64/i386. On the Radeon, three-second
reference and app-key swap1 runs returned182/181 frames, with swap wall means
16.500/16.493 ms. Both runtime keys and normal bounded exit were verified.
No improvement, physical tearing freedom or removal of the30/60 clamp has
yet been established by these light-scene smoke tests.

Four further three-second native-paced runs, reference/app-key and swap1/0,
returned179..181 frames without crashes. App-key alone showed no clear
difference in this light scene. Native swap1 returned in about13.3 ms mean;
swap0 returned in about0.23 ms. That is blocking wall time, not CPU utilization.
Own-thread CPU snapshots subsequently measured3.21% of one core for swap1
versus1.33% for swap0, with default nice0/SCHED_OTHER and no priority change.
Neither fast return nor these frame counts establish tearing-free scanout.

Installed game-library inventory identified LWJGL2.4.2 and Java6u65, not
the newer2.x source previously used as design reference. Its pinned public
`Display.sync` uses a1ms sleep/late-compensation loop and rebases on observed
time. Any JNI/library comparison must use that actual version and an owned
demo, not modify the original game jars.

Display and movie tearing need separate validation. A row-consistent capture
does not establish tear-free scanout. Global Disabled is only a manually
selected diagnostic condition; it is not automatically used by this probe.
An exclusive test requires separate runtime approval and is not implemented
in this first windowed prototype.

Reference: [Apple TN2133](https://developer.apple.com/library/archive/technotes/tn2133/_index.html),
[Apple QA1385](https://developer.apple.com/library/archive/qa/qa1385/_index.html).
