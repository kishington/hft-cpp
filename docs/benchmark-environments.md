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
- Placement suite run: GCC 14.2 Release, 100,000 messages, comparing unpinned
  and pinned modes. Sysfs reports capacity 322/max 2.05 GHz for CPUs 0-3 and
  capacity 1024/max 2.75 GHz for CPUs 4-7. The suite selected CPUs 4-7 for
  affinity. It found no CPUs in the kernel isolated CPU list, so isolated runs
  were skipped.
- `numactl`, `perf`, and `qemu-x86_64` were not found on the current command
  path. The process runs in PRoot; reported CPU topology and kernel details may
  not expose all physical-device and scheduler behavior.

This environment validates compilation, functional behavior, and undefined
behavior checks on GCC/AArch64. It is not a representative bare-metal HFT
benchmark environment. This session has no local x86 or NUMA host and no
kernel-bypass-capable NIC. GitHub Actions has been used as an external x86
build/test runner; it has not supplied a NUMA or NIC runtime environment. No
DPDK runtime or kernel-bypass performance result is claimed.

### Mobile placement comparison

`python3 scripts/benchmark_suite.py --build-dir /tmp/hft-cpp-build-termux
--messages 100000` ran an unpinned baseline and affinity mode. The values below
are from one instrumented session and should not be treated as stable hardware
claims:

| Workload | Unpinned throughput | Pinned throughput | Unpinned latency p99 / p99.9 | Pinned latency p99 / p99.9 |
|---|---:|---:|---:|---:|
| SPSC ring, 1P/1C | 2.50 M msg/s | 2.49 M msg/s | 1,844 / 1,872 µs | 829 / 830 µs |
| Message queue, 1P/1C | 1.01 M msg/s | 1.02 M msg/s | 1,236 / 1,760 µs | 1.17 / 19.9 µs |
| Message queue, 2P/2C | 1.68 M msg/s | 1.63 M msg/s | 102 / 524 µs | 72.9 / 181 µs |

Affinity selected the four high-capacity CPUs. Throughput changed little, while
some tail percentiles improved substantially; the 2P/2C queue throughput was
about 3% lower. This run is too short and the environment too constrained to
attribute the differences to affinity alone. Scheduler activity, CPU frequency,
thermal state, and instrumentation remain uncontrolled. Earlier automatic
selection chose CPUs 0-3, the lower-capacity cluster, and reduced queue
throughput materially; this motivated ranking CPUs by the Linux `cpu_capacity`
sysfs value where available.

The suite runs baseline, affinity, kernel-isolation, and NUMA placement modes
by default. It reports kernel-bypass as skipped because the DPDK receiver
requires explicit NIC provisioning and device ownership. On this phone, isolation
was skipped because the kernel reports
zero isolated CPUs; NUMA was skipped because `numactl` is unavailable and the
visible topology does not expose NUMA nodes. Thread affinity is supported, but
this process cannot reserve cores or reconfigure IRQ routing. Exclusive
isolation requires an appropriately configured host and privileges; it is not
emulated by pinning.

### Cross-architecture build lesson

The first GitHub Actions run failed in both GCC and Clang while compiling the
x86-only latency-timer benchmark: it used `std::atomic` without including
`<atomic>`. The mobile AArch64 build did not compile that project because the
timer uses x86-specific instructions, so local success did not cover the x86
source path. Adding the direct standard-library include addresses the observed
compile failure. The workflow must pass on both compilers before treating the
fix as validated there; this is a concrete reason to retain architecture
specific CI even when most development runs happen on the phone.

## External services researched (2026-12)

These are candidate environments, not environments used for the results above.
Availability, eligibility, and terms should be checked again before use.

### GitHub-hosted Actions: practical x86 build and test runner

The repository is public. GitHub documents standard public-repository runners
as free and unlimited, including a four-vCPU, 16-GB Linux x64 VM for
`ubuntu-24.04`/`ubuntu-latest`. The repository now contains
`.github/workflows/native-cxx.yml` to run GCC and Clang builds and tests there.
The runner is a fresh VM, and GitHub does not promise stable CPU
model, topology, frequency policy, or exclusive scheduling. Use it for
portability and correctness checks; treat benchmark numbers as noisy cloud-VM
measurements, not bare-metal latency evidence. See the [GitHub-hosted runner
specifications](https://docs.github.com/en/actions/reference/runners/github-hosted-runners?productId=actions&versionId=free-pro-team%40latest).

The initial x86 run `50297915238` validated the GCC build and native tests, but
predated the updated placement suite. The later run `50301306906` executed the
updated suite under both CI compilers. GitHub reported Ubuntu 24.04.5 on an
Azure hosted VM, Linux 7.0.0-1020-azure, x86-64, four allowed logical CPUs
across two distinct physical cores, and one visible NUMA node. GCC 13.3 and
Clang 18.1.3 builds and tests passed. The suite used physical CPUs 0 and 2 for
the ring affinity case; the four-worker queue case fell back to logical CPUs
0-3, sharing the two physical cores. Isolation was skipped because zero CPUs
were kernel-isolated; NUMA was skipped because only one node was visible;
DPDK runtime was skipped because this hosted VM does not provide an explicitly
provisioned NIC and device ownership. The DPDK target is compile-tested in a
separate job.

The 50,000-message placement smoke run reported these queue/ring throughput
medians (million messages/second):

| Compiler | Workload | Unpinned | Affinity |
|---|---|---:|---:|
| GCC 13.3 | SPSC ring | 40.12 | 39.75 |
| GCC 13.3 | Queue 1P/1C | 10.19 | 9.26 |
| GCC 13.3 | Queue 2P/2C | 12.07 | 13.89 |
| Clang 18.1.3 | SPSC ring | 29.04 | 28.65 |
| Clang 18.1.3 | Queue 1P/1C | 9.12 | 8.20 |
| Clang 18.1.3 | Queue 2P/2C | 8.98 | 12.56 |

Affinity changed ring throughput by about 1% in this run, reduced queue 1P/1C
throughput by about 9% with both compilers, and raised queue 2P/2C throughput
by about 15% with GCC and 40% with Clang. The opposing results show that a
pinning effect depends on workload and compiler in this smoke test; they do not
establish a stable causal gain. The VM was shared, the four queue workers ran
on only two physical cores, there was no kernel isolation, and only one hosted
run was collected. Scheduler placement and SMT contention are plausible
contributors, but the data does not isolate them.

These figures are not directly comparable with industry HFT results: this is a
shared cloud VM, a short queue microbenchmark with a particular payload and
timing harness, and no production feed or order workload. Industry numbers
come from different CPUs, NICs, workloads, batching policies, clock methods,
and isolation. A meaningful comparison needs the same workload on documented
bare metal with repeated trials. To narrow the gap against a production target,
first control CPU/core placement and system noise, then profile cache-line
traffic, atomic contention, payload copies, and timestamp overhead before
changing the queue algorithm.

### Hosted DPDK compile check

The optional DPDK receiver compiled successfully in GitHub Actions run
`50318767243`, job `dpdk-compile`. The runner reported Ubuntu 24.04.5 LTS,
GitHub image `ubuntu-24.04` version `20261129.29.1`, and Linux
`7.0.0-1020-azure`. `lscpu` reported x86-64 on an AMD EPYC 9V45 96-Core
Processor with 4 visible logical CPUs, one socket, 2 cores per socket, 2
threads per core, one visible NUMA node, and CPUs 0-3 in that node. Treat this
as a shared hosted VM’s reported topology; it is not an isolated bare-metal
measurement environment.

The build used GCC 13.3.0, CMake 3.31.6, and DPDK 23.11.7, with C++20 Release
configuration and no `-march=native` option. Commands:

```sh
cmake -S . -B build-dpdk -DCMAKE_BUILD_TYPE=Release \
  -DHFT_CPP_BUILD_DPDK_FEED_HANDLER=ON
cmake --build build-dpdk --target dpdk_feed_handler --parallel 2
```

The `dpdk_feed_handler` target compiled successfully. This is compile
validation only: the runner did not start the receiver, expose a provisioned
NIC, or configure hugepages, VFIO/IOMMU, IRQ affinity, or device ownership.
It provides no evidence about DPDK packet rate or latency.

### CloudLab: candidate for bare-metal NUMA and DPDK

CloudLab provides bare-metal systems and networking suitable for controlled
systems research. Access requires an account and membership in an approved
project; it is a research testbed, not instant anonymous compute. Some
published CloudLab DPDK experiments specify Mellanox or high-performance Intel
NICs and separate experimental networks. If access becomes available, inspect
the specific node inventory for multiple NUMA nodes and suitable NICs before
booking, then compare kernel networking and DPDK on isolated experimental
links. See the [CloudLab manual](https://docs.cloudlab.us/cloudlab-manual.html)
and an [example CloudLab DPDK setup](https://github.com/MMw-Unibo/INSANE).

### Chameleon and CNCF Community Infrastructure Lab: conditional fit

Chameleon offers free bare-metal research allocations with root and kernel
control, but usage is project-based and intended for open research. Its current
eligibility policy emphasizes research-community users and public research
outputs, so it is not an assured personal HFT lab allocation. See [account and
project requirements](https://chameleoncloud.readthedocs.io/en/stable/getting-started/)
and [eligibility](https://www.chameleoncloud.org/learn/frequently-asked-questions/).

CNCF's Community Infrastructure Lab advertises free x86/ARM bare metal, but
requires fully open-source code, cloud-native testing, and a later experience
blog post; priority goes to CNCF projects and member-company developers. This
systems laboratory is not currently a clear match for those usage criteria.
See the [CNCF CIL criteria](https://www.cncf.io/community-infrastructure-lab/).

The DPDK Community Lab is primarily infrastructure for automated DPDK project
patch testing, with access to independent lab testing described as a DPDK Gold
member benefit. It is not a general-purpose free shell on which to run this
repository's arbitrary benchmark. See [DPDK lab scope](https://core.dpdk.org/lab/)
and [membership access](https://www.dpdk.org/about/join/).

### Current access outcome

GitHub Actions has now provided an x86-64 Ubuntu hosted runner for compiler,
test, and short placement-smoke validation. It exposed only one NUMA node and
no isolated CPUs; it is not a NUMA or kernel-bypass environment. CloudLab is
still the strongest candidate for multi-node NUMA and DPDK work if an eligible
project grants access. Do not claim those environments were tested until code
has actually run on suitable hardware. This repository is public,
so making its source available to a runner is acceptable; still keep credentials,
private data, and unrelated private code out of runner jobs.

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
There is no feed-handler or packet-processing benchmark target in this
repository yet, so the suite reports kernel-bypass mode as unavailable. The
standard GitHub-hosted VM is not provisioned with a dedicated NIC, VFIO/IOMMU
ownership, or hugepages for meaningful DPDK measurements. Add a kernel-network
baseline and a packet workload before attempting a kernel-bypass comparison on
a specifically provisioned bare-metal runner. Do not change host network
ownership or bind a device during ordinary repository validation.

The repository is public, and its source may be used on public runners. Keep
credentials and unrelated private data out of workflows. Results still need an
exact environment record and must not be presented as bare-metal performance
when collected on a shared hosted VM.
