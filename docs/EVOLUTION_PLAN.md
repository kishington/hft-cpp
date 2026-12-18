# Architecture Context and Evolution Plan

This document explains how the modules in this repository fit together, the engineering rationale behind recent commits, and the phased refactoring roadmap for moving from isolated micro-experiments to a cohesive low-latency market-data and order-book pipeline.

## Project goal

Build a verifiable, reproducible C++20 low-latency trading-systems laboratory where every performance claim is backed by tests, sanitizers, explicit timing boundaries, and documented hardware/OS metadata.

The long-term technical target is an end-to-end deterministic pipeline:

```text
UDP / DPDK RX (project 8)
    -> MDP1 decode & sequence tracking (project 8)
    -> Wait-free SPSC ring handoff (project 2)
    -> Zero-allocation limit order book (project 1)
```

Supporting modules (`3-lockfree-message-queue`, `4-numa-optimization`, `5-latency-timer`, `6-cache-optimization`, `7-branch-prediction`) isolate specific concurrency, memory-placement, CPU-counter, cache, and branch behaviors before or alongside integrating them into the main pipeline.

## Logic behind recent commits

Understanding why recent PRs were structured the way they were prevents accidental regressions:

1. **PR #1 & commit `bf5404b` (`Repair bounded message queue and native benchmarks`)**
   - Replaced the original linked-node lock-free queue with a bounded sequence-stamped ring design backed by pre-allocated slots, avoiding dynamic node allocation and unsafe reclamation/ABA issues.
   - Reduced the order book from a huge inline object to a bounded order-node pool with index-linked per-level FIFO lists, making memory footprint explicit and bounded.
2. **PR #3 & PR #4 (`35c4292`, `4cb2a60`, `5f23b41` — placement benchmark modes and hosted x86 evidence)**
   - Added `projects/common/benchmark_affinity.hpp` and `scripts/benchmark_suite.py` with capability-aware modes (`baseline`, `pinned`, `isolated`, `numa`, `kernel-bypass`), skipping unavailable modes explicitly instead of fabricating results on mobile PRoot or shared cloud VMs.
   - Ranked CPUs by Linux sysfs `cpu_capacity` so heterogeneous ARM cores do not silently pin latency benchmarks onto low-power cores.
   - Separated GitHub-hosted x86-64 CI results from bare-metal claims in `docs/benchmark-environments.md`, and replaced coaching-style notes with design trade-off explanations.
3. **PR #5 (`5aecb9c` — repository layout)**
   - Added a concise directory tree in `README.md` so contributors can locate projects, shared helpers, scripts, and CI quickly.
4. **PR #6 (`a86d458`, `5f43c4b`, `6ed8a04`, `2574014` — feed handler, C++20 fix, lessons, DPDK CI)**
   - Built `8-feed-handler` with a 36-byte big-endian `MDP1` protocol, allocation-free `std::span` parser, modular 32-bit sequence tracker, and RAII kernel UDP receiver before attempting kernel-bypass measurements.
   - Reused a single `steady_clock` deadline across `recvmsg` / `poll` retries so readiness races or `EINTR` do not reset caller timeouts.
   - Replaced removed `std::random_shuffle` in `6-cache-optimization` with seeded `std::shuffle` (`std::mt19937`) after Clang 21 exposed the C++20 portability break.
   - Added a separate `dpdk-compile` CI job in `.github/workflows/native-cxx.yml` while explicitly marking DPDK runtime performance as untested without a provisioned NIC.

## Current technical gaps

- **Project isolation:** `projects/1` through `projects/8` compile and test independently; there is no connected feed-to-orderbook replay binary yet.
- **Hot-path allocations in `1-cache-optimized-orderbook`:** Order ID lookup uses `std::unordered_map` (allocates hash nodes on insert), matching returns dynamically allocated trade vectors, and best bid/ask discovery scans `O(number of price levels)`.
- **Deferred NUMA module (`4-numa-optimization`):** Excluded in `CMakeLists.txt` pending API, ownership/lifetime, and `libnuma` dependency fixes.
- **Sanitizer & warning coverage in CI:** `.github/workflows/native-cxx.yml` currently runs Release builds (`g++`, `clang++`) and `dpdk-compile`. It does not yet run ASan, TSan, or UBSan jobs (and ASan cannot initialize in Android PRoot). Clang Release builds also emit unused-variable warnings in assert-based `7-branch-prediction` tests.
- **Profiling & controlled trials:** Loopback `bench_feed_handler` trials need matched alternating poll-first vs. direct-first runs with `perf`/`strace` on an x86-64 host where those tools exist.

## Phased evolution plan

### Phase 1: Hardening and CI coverage
- Add an x86-64 sanitizer CI job in `.github/workflows/native-cxx.yml` covering ASan + UBSan (all default targets) and TSan (queue/ring-buffer/feed-handler concurrency tests).
- Resolve the unused-variable warnings in `projects/7-branch-prediction/test_branch.cpp` under Clang Release (`NDEBUG`).
- Either repair ownership, lifetimes, and `libnuma` detection in `4-numa-optimization` (gating tests cleanly when single-node) or move it to an explicit `archive/` or `experimental/` location so the default numbering has no broken gap.

### Phase 2: Zero-allocation order book hot path
- Replace `std::unordered_map` in `1-cache-optimized-orderbook` with a bounded open-addressed or intrusive ID table pre-allocated at construction.
- Replace allocating `std::vector` trade returns with a caller-supplied output buffer/span or fixed-capacity callback interface.
- Add a bitset or hierarchical summary over price levels to turn best-bid/ask discovery from `O(levels)` scan into `O(1)` / word-scan, keeping a baseline-vs-indexed benchmark comparison with identical workloads.

### Phase 3: End-to-end feed-to-book pipeline
- Create an integration target (or expand `8-feed-handler`) that replays a deterministic sequence of `MDP1` messages (normal updates, gaps, duplicates, out-of-order packets) from the parser/receiver across `2-waitfree-ringbuffer` into `1-cache-optimized-orderbook`.
- Measure and report stage-by-stage latency distributions (decode, ring handoff, book apply) separately from socket/loopback transport time.

### Phase 4: Controlled x86-64 and kernel-bypass evaluation
- On a dedicated x86-64 Linux host, run alternating poll-first vs. direct-first `bench_feed_handler` trials and capture `perf` / syscall profiles before changing batching (`recvmmsg`) or wait policies.
- Only on a deliberately provisioned NIC host (hugepages, VFIO/IOMMU, isolated cores, documented NUMA/NIC topology), run matched kernel UDP vs. DPDK RX comparisons using identical packet streams and timestamp boundaries.
