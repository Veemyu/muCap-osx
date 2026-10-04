# CPU conversion and bounded caching experiments

The default remains `--convert native` (runtime SSE2/scalar). Explicit
alternatives are `native-vex`, `native-cache` and `native-vex-cache`.
They retain the fixed output cadence, BT.709 limited-range matrix and
centered2x2 chroma. No global ISA compiler flags or queue growth.

## AVX1, not AVX2

Sandy Bridge has AVX1. The new kernel uses128-bit VEX integer operations,
not256-bit AVX2 integer arithmetic. It sums2x2 chroma components before
applying the linear coefficients, reducing multiply work without changing
rounding or pixel results. The measured gain is therefore **not attributable
to VEX encoding alone**.

The baseline C wrapper and SSE2 path remain baseline-compiled. Only the
explicit NASM kernel uses AVX, gated by the existing FFmpeg runtime CPU/OS
AVX detection. Unsupported requests fail; they never silently select SSE2.

### Upper-state cleanup is an explicit contract

VEX128 writes clear the upper half of their destination, but do not
necessarily clean upper state inherited in other registers from a caller.
Dirty256-bit state followed by legacy SSE can incur transition penalties.
The VEX wrapper clears upper state at entry and all exits; the row kernel
also uses `vzeroupper` at entry/exit before returning to baseline C.

Tests deliberately dirty an upper YMM register before calling the converter,
verify cleanup afterwards and compare pixel results. On x86_64 the dirty
register is15, unused by the row kernel. This checks the state postcondition;
it is not a measured transition-penalty benchmark.

### Actual legacy-toolchain problem

The initial Clang3.0 `-mavx` experiment failed byte-exact tests. Its generated
assembly requested a shift from `xmm14`, but the decoded object shifted
from `xmm6`. This target's integrated assembler corrupted the extended-register
encoding; the installed external assembler rejected AVX mnemonics.

The production experiment therefore uses the already pinned NASM2.13.03
for the isolated kernel, not a patched object, forced low-register workaround,
modern runtime dependency or upgraded system compiler. The baseline-compiled
wrapper emits the audited `vzeroupper` encoding directly. Both x86_64 and
i386 pass scalar-reference, tail, unaligned/padded, negative-stride and
upper-state tests with the real10.6 SDK.

## Efficient software caching, not larger queues

Cached modes compare the current tightly packed BGRA image with the previous
input and reuse the existing I420 image only for an **exact byte match**.
On a miss, normal conversion runs. The comparison's cost is included in
conversion timing.

One already allocated BGRA pool slot remains `FRAME_HELD` until comparison/
conversion completes. No additional BGRA cache buffer, full-frame cache copy
or additional I420 cache is allocated. Pool size stays5; queue limit stays2.
Publication/release still uses the existing mutex ownership protocol.
Cache hits do not suppress encoding, change PTS or count as CFR cadence repeats.

The8GiB of RAM provides headroom, not a reason to accumulate frames.
Five1680x1050 BGRA buffers occupy35,280,000 bytes, before PBO/encoder storage.
One frame is7,056,000 bytes, already larger than the processor's6MB shared
cache. Two input rows plus their Y/U/V output need about18,480 bytes,
which favors row-pair locality rather than another large staging buffer.
Do not assume64-byte base alignment from `av_image_alloc(...,64)`: that
argument aligns strides, while the underlying allocator determines base
alignment. Existing unaligned loads remain safe.

## CPU-only measurements on the target

These are synthetic converter measurements, not Minecraft frame-time results.
The benchmark preallocates five inputs, checks scalar equality outside the
timed loop and creates no window, GPU context, encoded movie or file output.

| Case | SSE2 mean | Experimental mean | Evidence |
| --- | --- | --- | --- |
| Moving, revised VEX kernel | 3.457 / 3.474 ms | 2.850 / 2.827 ms | Reversed-order runs,180 conversions each |
| Moving, SSE2 cache | 3.485 ms | 3.477 ms | No hits; difference is within noise |
| Repeated pairs, SSE2 cache | 3.466 ms | 2.272 ms | 90/180 hits |
| Static, SSE2 cache | 3.472 ms | 1.067 ms | 179/180 hits |
| Repeated pairs, VEX cache | 3.466 ms reference | 1.954 ms | 90/180 hits; combined candidate |

The revised VEX kernel reduces converter work by about18% in these runs.
An earlier correct but less efficient VEX kernel measured about3.56 ms and
offered no benefit; factoring chroma and reusing expanded components matters.

A short, no-file cache integration probe acquired/encoded120 frames without
logged deadline/queue loss, had57 exact-input cache hits and2.363 ms mean
conversion/check work. This is not a one-minute CPU-candidate qualification
or proof of a game-FPS improvement.

```sh
ssh TARGET_HOST 'cd muCap-osx && make ARCH=x86_64 SDK=/Developer/SDKs/MacOSX10.6.sdk test-vex'
sh scripts/remote.sh media convert-bench --width 1680 --height 1050 \
  --frames 180 --convert native-vex
sh scripts/remote.sh media convert-bench --width 1680 --height 1050 \
  --frames 180 --convert native-cache --cpu-pattern repeat
```

For an explicitly selected gameplay candidate, the standalone script's
optional fourth argument chooses conversion. Omitting it preserves `native`:

```sh
sh ~/muCap-osx/scripts/record-1680x1050-60.sh gl-blit linear automatic native-vex-cache
```

No scripts change global Beam Sync. Full integer60/movie/gameplay comparisons
and long-run ownership/latency qualification remain necessary before promotion.

## Next CPU test points

- Separate arithmetic factoring from ISA encoding with an equivalent SSE2
  kernel before claiming an AVX-only gain.
- Measure cache hit rate and miss overhead in the same gameplay scene;
  don't extrapolate synthetic static-frame savings.
- Evaluate private, validated C99 `restrict` contracts against actual Clang3
  code generation. Preserve unaligned accesses and negative strides.
- Profile scheduling/false sharing before changing layout or synchronization.
  Do not replace the current eviction/held-frame protocol with a simple SPSC ring.
- Keep C99/pthreads until real10.6 feature/link tests establish any useful
  C1x/C11 alternative. Language mode alone does not make the code faster.

  ## Actual C99/C1x/C11 feasibility

  Artifact-only research PoCs were compiled, linked and executed with the
  real10.6 SDK/Apple Clang3.0 on x86_64 and i386. Twelve supported-path runs
  passed: restrict/overlap contracts, extent/alignment checks and a small
  mutex-protected ownership queue, under both C99 and C1x.

  | Feature | Actual target result |
  | --- | --- |
  | `-std=c99` | Supported; production default |
  | `-std=c1x` | Accepted, but `__STDC_VERSION__` still reports199901 |
  | `-std=c11` | Rejected |
  | `_Static_assert` | Works as an extension; false assertions reject compilation |
  | `_Alignas`, `_Atomic`, `stdatomic.h` | Unsupported/missing |
  | `_Thread_local`, `__thread` for10.6 | Unsupported |
  | C99 aligned attributes, `posix_memalign` | Supported |

  Upstream Clang3 release notes do not establish Apple-fork feature support.
  Actual target `restrict` emits LLVM noalias metadata, but ordinary/restricted
  instructions in this PoC were identical; C99/C1x also produced identical
  instructions. No performance gain is established, and no production interface
  was annotated speculatively.

  The modern-host atomic PoC is **not** a target atomic implementation. Keep
  pthreads and the existing queue/eviction/held-frame protocol. Check any future
  private noalias/extent contract before adding `restrict`; never turn previously
  unchecked overlap into undefined behavior or presume allocator alignment.

  References: [Intel processor specification,6MB cache](https://www.intel.com/content/www/us/en/products/sku/53470/intel-core-i72675qm-processor-6m-cache-up-to-3-10-ghz/specifications.html),
[Intel AVX/SSE transition discussion](https://www.intel.com/content/dam/develop/external/us/en/documents/11mc12-avoiding-2bavx-sse-2btransition-2bpenalties-2brh-2bfinal-809104.pdf).
