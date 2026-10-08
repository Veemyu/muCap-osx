# muCap-osx

**A low-latency screen-recording research project for legacy macOS.**
The current prototype captures a live display through OpenGL, converts frames
to H.264 and writes constant-frame-rate (CFR) MOV files using a bounded
pipeline.

> [!WARNING]
> This is an early research prototype, not a finished desktop recorder.
> A user-facing GUI, microphone capture, system-audio capture and general
> gameplay qualification are not implemented. A successful CFR movie does
> not by itself prove that every source frame was captured.

> [!IMPORTANT]
> The primary runtime target is **Mac OS X 10.6.8** on Intel x86_64/i386.
> H.264 encoding is software-based; GPU-backed capture does not mean
> hardware H.264 encoding. Leopard, Tiger and PowerPC are not currently
> supported.

## Project status

The project has demonstrated one-minute, live-content CFR recording on its
Snow Leopard test machine. Its best-qualified controlled-scene path uses the
legacy CGL front buffer, an owned framebuffer and PBO readback. The current
design keeps capture buffers and queues bounded, accounts for cadence repeats
separately from capture losses, and preserves a software conversion reference.
Experimental backends remain opt-in.

My test machine is a MacBookPro8,2 with a Sandy Bridge Core i7, Radeon
HD 6750M (512 MiB), Intel HD 3000, 8 GiB RAM, Xcode 4.2 and the Mac OS X 10.6
SDK. The built-in display reports a fixed rate of `74375/1242`
(59.883252818 Hz), not exactly 60 Hz. See the measured evidence and limits
before interpreting a test result.

## Quick start

Start with the [build guide](docs/build.md), which explains the modern editing
host, the Snow Leopard build target, pinned media dependencies and tests.
Public target-side recording/diagnostic launchers use POSIX shell and native
C samplers, with no Python installation required on Snow Leopard.
After building the media probe, run a bounded capture from the checkout root
on Snow Leopard:

```sh
mkdir -p artifacts
./build/x86_64/tinyrec-media-probe capture --snapshot gl-fbo --pipeline 1 \
  --convert native --width 1680 --height 1050 --fps native \
  --frames 1800 --timeout 60 --output artifacts/my-capture.mov
```

This is a prototype command, not a promise of drop-free capture from every
game or display configuration. Recording and export paths use CFR only:
`native`/`auto` select a fixed rational rate, while integer `60` uses an exact
60/1 output grid and explicitly counts cadence repeats.

> [!NOTE]
> Capture, file writing and the diagnostics do not change global Beam Sync,
> display modes, audio routing, process priority or GPU selection. Read the
> test instructions before launching a visible test window or changing game
> settings.

## Documentation

| Document | Contents |
| --- | --- |
| [Documentation index](docs/README.md) | Guide to the technical documentation |
| [Architecture and project scope](docs/architecture.md) | Data flow, invariants, capabilities and limitations |
| [Build and test guide](docs/build.md) | Host/target prerequisites, builds, dependencies and tests |
| [Usage and recording guide](docs/usage.md) | Capture, gameplay diagnostics, raw output and export |
| [Frame-rate policy](docs/framerate.md) | CFR clocks, retiming and future A/V synchronization |
| [Target results](docs/target-results.md) | Measurements, decisions, negative results and qualification gates |
| [CPU optimization experiments](docs/cpu-optimization.md) | SSE2/VEX conversion, cache behavior and C99/C11 findings |
| [Graphics diagnostics](docs/diagnostics/README.md) | Quartz Debug, Driver Monitor, CPU/GPU and queue telemetry |
| [Presentation probe](probes/frame_pacing/README.md) | Bounded public-API display-pacing experiment |
| [Developer journal](journal.md) | Chronological milestones and links to their evidence |
| [Roadmap and open work](https://github.com/Veemyu/muCap-osx/issues) | Tracked features, performance work and qualification gaps |

## License

Project code is **GPL-2.0-or-later**; see [`COPYING`](COPYING). Review the
licenses and source-distribution obligations of pinned third-party
dependencies before redistributing a build.
