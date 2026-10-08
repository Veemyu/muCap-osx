# Build and test guide

## My development setup and the build target

I edit the project on a modern Apple Silicon Mac and build/run the Intel
recorder on my Snow Leopard MacBook Pro. My target toolchain is Xcode 4.2,
Apple Clang 3.0 and `/Developer/SDKs/MacOSX10.6.sdk`. A modern host build does
not establish compatibility with that SDK or GPU driver.

The commands below run from a checkout's root on the machine indicated.
They do not require my private remote automation, SSH configuration or folder
layout. Local recording and diagnostics use POSIX shell and native C tools:
**no Python or pip installation is required on Snow Leopard.** Modern-host
movie verification uses Python 3 and FFmpeg/ffprobe, with no third-party Python
packages.

## Host tests

On a modern Mac with Clang and make:

```sh
make test
python3 tests/test_diagnostic_launcher.py
```

The C tests cover metrics, native conversion, diagnostic CSV handling and
rational pacing. The Python test uses fake processes to check the shell
launcher's error/cleanup behavior without capture hardware. These tests are
not a substitute for the real Snow Leopard build/runtime checks.

## Core builds on Snow Leopard

From the checkout root, with Xcode 4.2 and its SDK installed:

```sh
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk all test
make ARCH=i386 SDK=/Developer/SDKs/MacOSX10.6.sdk all test
```

The Intel i386 build explicitly enables SSE2. The `all` target builds
`tinyrec-probe`; it does not build the media recorder or its dependencies.

## Fetch pinned dependencies on a suitable download host

```sh
sh scripts/dependencies.sh fetch
```

This needs `curl`, `tar` with support for the pinned archive formats, and
`shasum`. The script verifies
[`dependencies.sha256`](../dependencies.sha256) against the revisions in
[`dependencies.lock`](../dependencies.lock). Use a modern download host if
the legacy target cannot access the HTTPS endpoints or extract xz archives.
Transfer the checkout and extracted `deps/sources/` directories to the target
using your preferred method. No personal connection configuration is required
by the public scripts.

## Build media dependencies and tools on Snow Leopard

After placing the extracted sources in `deps/sources/`:

```sh
sh scripts/dependencies.sh build x86_64
sh scripts/dependencies.sh build i386
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk media
make ARCH=i386 SDK=/Developer/SDKs/MacOSX10.6.sdk media
```

The script builds NASM 2.13.03, pinned x264 and reduced FFmpeg 4.4.6 locally
under ignored `deps/`, without a global installation. NASM 2.13.03 is pinned
because 2.16.03 failed with the legacy Clang 3.0 toolchain. Dependencies are
static and architecture-specific; outputs live under `deps/prefix/<arch>/`.
The dependency build creates an x86_64 NASM executable, so its build host must
be capable of running x86_64 programs; an i386 output is not evidence of a
32-bit-only machine build.

FFmpeg is restricted to the necessary MOV/MP4 muxing/file functionality and
scaling libraries, not networking, decoders, demuxers or general untrusted
media processing. This legacy version is not a modern security baseline.
Distributions must include applicable dependency licenses, corresponding
source and build instructions.

## Additional target tools and tests

```sh
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk monitor gpu-monitor scene
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk pacing-probe
make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk test-vex
make ARCH=i386 SDK=/Developer/SDKs/MacOSX10.6.sdk test-vex
```

`test-vex` requires the pinned NASM and libavutil dependency build. It exercises
the AVX candidate only when the CPU/OS support is available; see the
[CPU experiments](cpu-optimization.md). Building `scene`/`pacing-probe` does
not automatically open their windows.

## Finite smoke probes on the target

```sh
./build/x86_64/tinyrec-probe devices
./build/x86_64/tinyrec-probe capture --frames 120 --fps 30
./build/x86_64/tinyrec-probe gpu --frames 120
./build/x86_64/tinyrec-probe compute --frames 30
./build/x86_64/tinyrec-probe frontbuffer --frames 120
mkdir -p artifacts
./build/x86_64/tinyrec-media-probe encode --frames 180 --output artifacts/example.mov
./build/x86_64/tinyrec-media-probe encode --width 1920 --height 1080 --fps 60 --frames 180
./build/x86_64/tinyrec-media-probe capture --frames 120 --paced 1
./build/x86_64/tinyrec-media-probe capture --frames 120 --pipeline 1
```

`encode` generates synthetic content, not gameplay. Capturing requires an
active Quartz GUI session. Read [usage](usage.md) and its limitations before
running visible scene or gameplay tests.

## Build outputs and troubleshooting

Build products are in `build/<arch>/`; fetched sources, archives and libraries
are in `deps/`. Recordings/logs are in `artifacts/`. These directories are
ignored, as is `.local/`, which I reserve for personal development automation.
Private automation is neither a public build prerequisite nor distributed
tooling.

Missing SDK/toolchain, dependency checksums, archive extraction support, disk
space or `deps/tools/bin/nasm` are explicit failure conditions. Do not silently
substitute a compiler/dependency and claim the same qualification.

See [contributing](../CONTRIBUTING.md) and
[target results](target-results.md) for methodology and build history.
