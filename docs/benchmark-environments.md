# Benchmark environment notes

Benchmark output is meaningful only with its execution environment and
measurement method. Record these details beside each result and compare only
workloads with materially similar topology, payload, compiler options, and
timing boundaries.

## Executed here: Android/Termux PRoot

- Architecture: AArch64, little endian.
- Kernel reported by PRoot: Linux 6.17.0-PRoot-Distro, build date 2025-10-10.
- Visible CPUs: 8 logical CPUs, a heterogeneous ARM layout reporting Cortex-A55
  and Cortex-A78 cores; one thread per core, one visible socket.
- Compiler: GCC 14.2.0. CMake: configured using the Termux `PREFIX` environment.
- Build: C++20, Release, portable compiler flags (no `-march=native`).
- Tests: default CTest targets, plus a UBSan-instrumented build.
- Queue benchmark: 3 trials, 100,000 messages per producer per trial, 256-byte
  payload, capacity 4096, 1P/1C and 2P/2C; threads were not pinned. Results
  and latency distributions are in the message queue README.
- `numactl`, `perf`, and `qemu-x86_64` were not found on the current command
  path. The process runs in PRoot; reported CPU topology and kernel details may
  not expose all physical-device and scheduler behavior.

This environment validates compilation, functional behavior, and undefined
behavior checks on GCC/AArch64. It is not a representative bare-metal HFT
benchmark environment. There is no x86 host, NUMA host, or kernel-bypass-capable
network interface attached to this session, and no remote execution service is
available here. Consequently, no results are claimed for those environments.

## Running on additional target environments

When a suitable runner is provisioned, execute the same source revision and
record the command, compiler and version, build flags, CPU model and topology,
kernel, process/container or VM context, affinity, frequency policy, NUMA
placement, NIC and driver details for network tests, warmup, trial count, and
payload/workload parameters. Keep raw output with the notes. Do not compare
measurements without explaining remaining workload and platform differences.

### x86-64

Build with GCC and Clang in separate clean CMake directories. Run all tests and
sanitizers before benchmarking. Report whether `-march=native` was enabled and
include CPU model, microcode if available, kernel, governor/frequency policy,
and CPU affinity. Compare pinned and unpinned runs separately.

### NUMA

Use a machine with multiple NUMA nodes. Capture `numactl --hardware`, then
measure local-node and cross-node placements using explicit CPU and memory
binding. Record the CPU and memory node placement of every worker and the data
structure. Avoid claiming NUMA effects based only on a single-socket host.

### Kernel-bypass networking

This requires compatible hardware and an installed/configured stack (for
example, DPDK with a supported NIC and hugepage/IOMMU setup, or another
documented userspace networking stack). First record NIC model, firmware,
driver, queue configuration, link speed, CPU/NUMA affinity, and packet size.
Run only where the runner is explicitly provisioned for this purpose; do not
change host network ownership or bind a device as part of ordinary repository
validation. Compare packet rate and latency against a documented kernel-network
baseline with the same packet workload.

Remote runners, when made available, must be explicitly connected to the task
and their access controls reviewed. Do not upload private source to a public
service merely to obtain a benchmark number.
