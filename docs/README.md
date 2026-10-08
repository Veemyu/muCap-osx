# Documentation

This index separates current setup/operation guidance from measured results
and historical experiments. Claims about performance should be read with the
conditions and limitations recorded in the linked reports.

## Start here

- [Project architecture and scope](architecture.md)
- [Build and test guide](build.md)
- [Usage and recording guide](usage.md)
- [Developer journal](../journal.md)
- [Roadmap and open work](https://github.com/Veemyu/muCap-osx/issues)

## Technical references

- [Frame-rate policy and audio synchronization](framerate.md)
- [Target measurements and qualification limits](target-results.md)
- [CPU conversion, SIMD and caching](cpu-optimization.md)
- [Graphics, CPU/GPU and queue diagnostics](diagnostics/README.md)
- [Owned presentation/pacing probe](../probes/frame_pacing/README.md)

## Evidence and interpretation

`target-results.md` contains both superseded feasibility measurements and the
latest qualified controlled-scene result. Historical rows are retained to show
why the implementation evolved; they are not all current performance claims.
Synthetic benchmarks, raw driver counters, output frame counts and short
gameplay samples have explicit limits and must not be treated as equivalent to
drop-free, unique-source-frame gameplay recording.
