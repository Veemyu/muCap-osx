# Snow Leopard graphics diagnostics

My test machine has Quartz Debug and OpenGL Driver Monitor installed in
`/Developer/Applications/Graphics Tools/`. These tools complement muCap's
stage timings; they do not establish hardware H.264 encoding.

## Quartz Debug: Beam Sync

Open Quartz Debug locally and use its Beam Sync controls. I tested Disable and Force on my target. A recorded test also
shows Disable selected; this verifies the displayed selection, not an
independent measurement of compositor enforcement.

| Mode | Historical Apple description |
| --- | --- |
| Automatic | Coalesces updates with display synchronization where applicable. |
| Disable | Disables system-wide beam synchronization, including coalesced updates; drawing may block less, but tearing is possible. |
| Force | Forces coalescing/synchronization across applications. Useful as a separate diagnostic condition. |

Beam Sync affects the **system**, not just muCap. It is distinct from the
game's VSync and the recorder's context-local swap interval. The recorder
currently reports swap interval0; that does not disable global Beam Sync.

Before changing the mode, note the exact original selection. Hold one mode
fixed for paired backend comparisons, then restore the original selection
manually. Do not substitute Force for an original Automatic or Disabled
state. Do not change game settings or window size at the same time.

Initial diagnostic tests used manually selected Disable. After observing
severe tearing, I restored Automatic; subsequent comparisons hold
Automatic fixed. Disable is **not** an automatic muCap setting.
Scripts never click Quartz Debug controls or invoke private setters.
Tearing is acceptable for diagnosis only, not a silently accepted normal
recording feature. Keep the tool panel outside any analyzed gameplay ROI.

## OpenGL Driver Monitor: an empty graph is initially normal

1. Choose **Monitors > Driver Monitors**, then the active Radeon driver.
2. Click **Parameters** to open the parameter drawer.
3. Double-click a parameter, or drag it into the list below the graph.
   Adding parameters starts displaying data.
4. Check the Action menu and Show column if a parameter is disabled or hidden.
5. Under Preferences, check the sampling interval and optionally enable
   descriptive names. Apply changes.

The available parameters are driver-dependent. Use the parameters actually
offered by this Radeon driver; examples in Apple's guide need not exist here.
If the parameter drawer itself is empty or added parameters remain blank,
record the driver/tool versions and this limitation rather than reporting
zero GPU load. Recheck driver selection and enabled parameters before
assuming the hardware exposes no counters.

**Units matter:** byte throughput is measured per sampling interval and is
not normalized to one second. For example,500 bytes over a two-second
interval is250 bytes/second. Time-based values are in nanoseconds; count
parameters have their own meanings.

Choose **Monitors > Renderer Information** to inspect renderer capabilities
and extensions. Monitor counters are **driver/system-wide**, not a direct
breakdown of Java, muCap and WindowServer GPU usage. Do not sum a parent
counter with its children and count the same work twice.

Keep monitoring overhead the same in both benchmark conditions, or leave
the monitor off in both. Remote monitoring is optional and must be enabled
explicitly; no scripts enable it or install additional tools.

## Interpreting muCap and gameplay measurements

CPU wall time around GL submission is not GPU execution time. Refresh,
copy/draw, readback/flush, mapping wait and CPU copy must be distinguished.
OpenGL Profiler and compatible Instruments are separate app-level tools;
Apple recommends them before Driver Monitor for ordinary performance work.

Keep the renderer, source, resolution, game settings, codec settings, Beam
Sync mode and monitoring configuration fixed. Compare backends **serially**,
not simultaneously on the same GPU. Include a no-recorder gameplay baseline.
Preserve the current `gl-fbo` reference and report unsupported experiments
explicitly rather than silently falling back.

File cadence, captured-image freshness and game frame times are separate
measurements. The target display reports59.883252818 Hz; a game reporting
70 FPS does not create a70-Hz display or70-FPS capture. Integer60 output
remains CFR, with expected cadence repeats counted separately from loss.
Lossy decoded frame hashes and HUD updates do not prove source uniqueness.

Use the controlled scene's visible frame IDs for live-capture qualification.
Its temporary window floats above ordinary game windows so that a running
game cannot silently replace the counter source. A covered/invalid counter
fails qualification; successful pipeline counts never override that failure.
Keep recordings, screenshots, monitoring data and logs in private ignored
artifacts; publish only non-sensitive summarized results.

## Selectable backends and repeatable comparisons

`gl-fbo` remains the reference. `gl-fbo-state` reuses constant GL draw state;
`gl-blit` copies directly from the desktop frontbuffer into an owned FBO.
`--cpu-copy linear` is a separate bottom-up CPU-copy/negative-stride
conversion experiment. All are explicitly selected; unsupported blits
fail rather than falling back.

After building `media` and `scene`, run locally on Snow Leopard only when the
floating animation window is acceptable:

```sh
sh scripts/compare-local.sh UNIQUE-AUTO-COMPARISON
```

The shell launcher runs five variants serially, then reverses their order
for a second round, retaining every run's files and reporting process failures.
It does not perform decoding: use the modern-host verifier described in
[usage](../usage.md) for each output. Native qualification requires consecutive
visible IDs; integer60 allows repeats but rejects unobserved IDs.

My earlier remote-supervised comparisons stored JSON reports and recorded
the source revision/dirty state and target binary MD5. These historical
reports are private artifacts, not outputs promised by the new local
comparison script. A source revision alone is not a compiled-binary identity.
The standalone script's Beam Sync label is manually supplied, not a getter
verification or setting change. Source-clock/visibility failures must not be
called capture success.

The default series is finite: five variants times two rounds, ten runs.
Each600-frame run records about ten seconds; the local scene has a30-second
bounded lifetime including startup/drain allowance. For a two-run comparison,
invoke `motion-record.sh` once for the reference and once for blit/linear.
No further scenes are launched after the selected series completes.

For locally initiated gameplay comparisons with CPU telemetry:

```sh
sh scripts/diagnostic-record.sh UNIQUE-GAME-REFERENCE --baseline 15
sh scripts/diagnostic-record.sh UNIQUE-GAME-BLIT --snapshot gl-blit \
  --cpu-copy linear --baseline 15
```

Run these separately in the same scene/settings and include a no-recorder
baseline. Each recording is integer60 CFR,3600 frames. The standalone script
on Snow Leopard also accepts optional positional backend, copy and Beam Sync
label arguments; no arguments retain the original baseline.
An optional fourth standalone argument, or the local launcher's `--convert`,
selects the [CPU conversion/cache experiments](../cpu-optimization.md).
It never changes the frame budget or Beam Sync. CPU-only `convert-bench`
does not open the rainbow window.

## Synchronized CPU/GPU/queue diagnostics

For a prepared game scene, holding Render Distance and Automatic fixed:

```sh
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk monitor gpu-monitor media
sh scripts/diagnostic-record.sh UNIQUE-NORMAL-DIAGNOSTIC --snapshot gl-blit \
  --cpu-copy linear --convert native-vex --gpu --baseline 15
```

Set the game condition manually and add `--pid PID` for its process.
This collects a no-recorder baseline, then one integer60 recording minute.
CPU/core and GPU samplers are separate processes from capture. Each has a
dedicated CSV writer thread and a bounded eight-row queue; samples are
timestamped before publishing, not when written. Recorder queue timings
are stored in preallocated memory and printed only after recording stops.
No GPU/process-CPU telemetry queries or diagnostic file writing are added
to its capture loop; only bounded in-memory timing/counter updates remain.

Both CSVs include absolute Mach-host nanoseconds, sample lateness and
explicit missed-slot counts. Recorder logs provide the same host epoch.
Output errors/overruns fail diagnostics, never silently drop or retimestamp
samples. CPU percentage uses100% per logical core; aggregate core counters
cannot identify which exact core a process used.

On this target, direct WindowServer task-info access is denied. Its CPU data
is collected separately with unprivileged stock `top`; no escalation.
The GPU monitor reads the public IORegistry `PerformanceStatistics` of
`ATIRadeonX3000`. These are **driver-wide raw counters**, not per-process
GPU percentages. Wait counters are not GPU utilization; `*PerSample`
values must not be normalized to seconds without confirming the driver's
sampling period. Inspect submit/read stamps for freshness. Unsupported
counter values are reported as unavailable, not zero.

Queue high-water, evictions, unavailable pool slots, stale-age drops,
publish-to-dequeue delay and source age distinguish recorder backpressure
from game/WindowServer synchronization. Keep monitoring identical in
paired Short/Normal and no-recorder/recorder conditions.

The raw IORegistry wait/count values are not cumulative counters to blindly
differentiate: preserve their driver-sample semantics. Two independently
started samplers need not have identical sampling phase; align by their
recorded absolute host timestamps, not by CSV row number or arrival time.

## Primary sources

- [Apple QA1236: Quartz Debug and Beam Sync](https://developer.apple.com/library/archive/qa/qa1236/_index.html)
- [Apple: Using OpenGL Driver Monitor](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/OpenGLDriverMonitorUserGuide/Using/UsingOGLDM.html)
- [Apple: Driver Monitor introduction and intended use](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/OpenGLDriverMonitorUserGuide/Introduction/Introduction.html)

These are archived guides. Actual installed menus and supported counters
take precedence; later examples are not a promise of10.6 API availability.
