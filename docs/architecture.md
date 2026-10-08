# Architecture and project scope

## Goal and target

muCap-osx is a small C99 screen-recording research prototype for Mac OS X
Snow Leopard 10.6.8. It prioritizes bounded memory, low latency, multithreaded
capture/encoding and measurable behavior over a large editor or streaming
feature set.

My test machine is a MacBookPro8,2 with a Sandy Bridge Core i7,
Radeon HD 6750M (512 MiB), Intel HD 3000 and 8 GiB RAM. The native 10.6 SDK and
Xcode 4.2 toolchain build x86_64 and i386. Tiger, Leopard, PowerPC and newer
macOS versions are not presently qualified.

The recorder's current target path is not a claim that all capture or encoding
work executes on the GPU. H.264 encoding uses software x264. No public
Quick-Sync or Radeon hardware-H.264 encoding path has been verified for this
Snow Leopard setup.

## Intended minimal recorder

The intended user-facing result is a small native recorder with a simple GUI,
selectable screen/window source and output resolution/frame rate, plus optional
microphone and system-audio recording if a compatible public/approved path is
available. Low latency, bounded multithreaded processing and exact loss
reporting take priority over an editor, scene mixer, streaming stack or
complicated production suite. The GUI and audio inputs are future work, not
current features; the [roadmap](https://github.com/Veemyu/muCap-osx/issues)
tracks them separately.

## Current data flow

```text
live display drawable
    -> refreshed legacy CGL front-buffer source
    -> owned offscreen FBO
    -> bounded PBO readback
    -> preallocated BGRA frame pool
    -> bounded capture/encoder queue
    -> BGRA-to-I420 conversion
    -> software x264
    -> MOV/MP4 mux and buffered file output
```

This describes the selected prototype route, not a promise that every optional
backend follows exactly the same path. The `gl-fbo` backend is the comparison
reference. Reusable-state, direct-blit, linear CPU-copy, VEX and exact-input
cache choices are opt-in experiments; unsupported operations fail rather than
silently selecting a different backend.

The live CGL drawable must be refreshed for each acquisition. An earlier fast
FBO path returned correct static pixels but captured a frozen desktop; it was
rejected after a moving visible frame-ID check. Current recording rejects
disabling that refresh.

## Ownership, queues and frame timing

- Capture uses five preallocated BGRA pool frames and at most two queued frames.
- Capture, conversion/encoding and writing are separated by explicit bounded
  ownership. Current H.264 encoding and buffered writing share the encoder
  worker.
- Overflow, unavailable pool slots, deadlines and stale frames are counted;
  frames older than 100 ms are not silently presented as fresh acquisitions.
- The CFR resampler retains the previous image when needed. Output cadence
  repeats/skips are reported separately from acquisition and pipeline losses.
- Optional exact-frame caching compares the current BGRA image byte-for-byte
  and reuses the existing I420 result only on a complete match. It adds no
  full-frame cache allocation or queue growth.
- Diagnostics timestamp samples at collection time and write through separate
  bounded worker queues; no diagnostic file writes occur in the capture loop.

The native panel rate is `74375/1242` (59.883252818 Hz). Integer-60 CFR
therefore needs occasional explicitly counted repeats. CFR output frame count
does not establish that every frame contains a unique live source image.
See [frame-rate policy](framerate.md) for clock mapping and future A/V drift
requirements.

## Implemented and not yet qualified

Implemented prototype capabilities include live main-display capture,
software H.264/MOV output, fixed-rate CFR timing, raw BGRA/RGB24 MOV probes,
native scalar/SSE2 conversion, an opt-in VEX128 kernel/cache, and diagnostic
capture/CPU/GPU/queue instrumentation.

The project is **not yet a complete audio/video recorder**:

- No production GUI or audio capture exists.
- Microphone input is not implemented. System audio would require a separately
  approved compatible loopback solution; no loopback driver is installed or
  integrated.
- Window listing exists in probes, but robust per-window recording is not
  implemented; the historical all-window compositor path stalled badly.
- Per-display selection and external-display refresh qualification are open.
- Target QuickTime playback, sustained disk behavior and longer gameplay
  qualification remain open.
- Controlled desktop animation qualification is not equivalent to
  exclusive-fullscreen gameplay, physical scanout/tearing proof or GPU-switch
  qualification.

## Evidence policy

The [target results](target-results.md) preserve negative, historical and
current measurements. A synthetic kernel timing is not an end-to-end gain;
raw Radeon registry waits are not GPU utilization; an exact CFR movie does not
prove unique source frames. Experimental changes stay opt-in until repeated
end-to-end tests meet the capture-content, loss and latency gates.

No automated step changes display mode, global Beam Sync, game settings,
audio routing, process priority or drivers. The fullscreen/OptiFine VSync configuration I tested is not toggled by the recorder or its
test scripts.
