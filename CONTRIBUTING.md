# Development workflow

The canonical repository is <https://github.com/Veemyu/muCap-osx>, branch `main`.

Create regular, small commits at coherent implementation or documentation
milestones. Use your own Git identity and attribute contributions accurately.
Do not amend or rewrite shared commits without coordination.

Keep personal connection settings and remote automation under ignored
`.local/`, never in public scripts or documentation. Public target-side
recording/diagnostic launchers must run locally without personal SSH defaults
or a Python installation. Describe my benchmark observations as my own,
without inventing independent confirmation or a separate test team.

Build the Intel targets with the real Snow Leopard 10.6 SDK; host-only tests
do not establish target compatibility. Keep recordings, benchmark logs,
downloaded dependency sources and binaries under the ignored artifact/build
directories. Commit the dependency lock/checksum manifests and build
instructions, not the generated libraries or private recordings.

All recording and export modes must produce **constant frame rate (CFR)**.
Native/Auto uses a fixed rational display rate; explicit integer FPS uses a
fixed output grid. Count intentional cadence repeats separately from actual
capture, queue, age and encoding losses. Never claim drop-free performance
from container FPS or output frame count alone: validate live image content,
timestamps, acquisition counts and latency.

Use existing target tests and record reproducible measurements in
`docs/target-results.md`. Do not silently change display timings, GPU selection,
audio routing or drivers.
