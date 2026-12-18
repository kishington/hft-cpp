# Architecture Context and Evolution Plan

This note lays out how the projects in this repository fit together, why recent changes landed the way they did, and the next steps for moving from standalone building blocks to an integrated market-data and order-book pipeline.

## Project goal

Build a C++20 low-latency systems repository where design choices and performance claims are backed by tests, sanitizers, explicit timing boundaries, and recorded hardware/OS details.

The target architecture is a replay and integration pipeline connecting the core modules:

```text
UDP / DPDK RX (project 8)
    -> MDP1 decode & sequence tracking (project 8)
    -> Wait-free SPSC ring handoff (project 2)
    -> Bounded-pool limit order book (project 1)
```

Today, the kernel UDP receiver (`feed_handler`) and optional DPDK receiver (`dpdk_feed_handler`) are separate RX entry points sharing the decoder and `sequence_tracker.hpp`. Sequence tracking counts forward gaps and ignores stale sequences, without gap recovery or retransmission. Before wiring the full pipeline, the downstream consumer contract and gap/drop policy need to be explicit.

Supporting modules (`3-lockfree-message-queue`, `4-numa-optimization`, `5-latency-timer`, `6-cache-optimization`, `7-branch-prediction`) isolate specific concurrency, memory-placement, timer, cache, and branch behaviors.

## Context behind recent commits

1. **PR #1 & `bf5404b` (queue and order-book rework):** Replaced the linked-node lock-free queue with a bounded sequence-stamped ring backed by pre-allocated slots, avoiding per-node allocation and ABA/reclamation hazards. Shifted the order book from a ~320 MB inline object to a bounded node pool with index-linked per-level FIFO lists.
2. **PR #3 & PR #4 (`35c4292`, `4cb2a60`, `5f23b41` — placement modes and x86 CI records):** Added `projects/common/benchmark_affinity.hpp` and `scripts/benchmark_suite.py` with capability-aware modes (`baseline`, `pinned`, `isolated`, `numa`, `kernel-bypass`), skipping unsupported modes explicitly rather than faking results on mobile PRoot or cloud VMs. Added sysfs `cpu_capacity` ranking so heterogeneous ARM cores do not silently pin benchmarks to slow cores, and separated shared GitHub VM smoke numbers from bare-metal claims in `docs/benchmark-environments.md`.
3. **PR #5 (`5aecb9c` — repository layout):** Added a top-level directory map in `README.md`.
4. **PR #6 (`a86d458`, `5f43c4b`, `6ed8a04`, `2574014` — feed handler, Clang C++20 fix, lessons, DPDK CI):** Added `8-feed-handler` (36-byte big-endian `MDP1` wire format, allocation-free `std::span` parser, modular 32-bit sequence tracker, RAII kernel UDP receiver) to establish a portable baseline before any DPDK comparison. Reused one `steady_clock` deadline across `recvmsg`/`poll` retries so `EINTR` or readiness races do not restart caller timeouts. Replaced removed `std::random_shuffle` in `6-cache-optimization` with seeded `std::shuffle` (`std::mt19937`) after Clang 21 failed to compile it, and added a compile-only `dpdk-compile` CI job.

## Current gaps

- **Independent default targets, no connected replay:** Default targets (`1, 2, 3, 6, 7, 8` on non-x86; `5-latency-timer` is x86-only and `4-numa-optimization` is disabled by default in `CMakeLists.txt`) build and test separately. Nothing feeds `8-feed-handler` output into `1-cache-optimized-orderbook` yet.
- **Order-book hot-path allocations and price scan:** `1-cache-optimized-orderbook` uses `std::unordered_map` for ID lookup (allocates hash nodes on insert), returns dynamically allocated `std::vector` trade logs on match, and scans `O(number of levels)` for best bid/ask.
- **Project 4 (`4-numa-optimization`):** Excluded in `CMakeLists.txt` pending ownership, lifetime, and `libnuma` fixes.
- **Release `NDEBUG` test assertions in project 7:** `projects/7-branch-prediction/test_branch.cpp` relies on `assert(...)`. Under `Release` (`-DNDEBUG`), assertions compile away—silently disabling checks and leaving local result variables unused (producing compiler warnings under `-Wall -Wextra`).
- **Sanitizer CI coverage:** `.github/workflows/native-cxx.yml` runs Release `g++`/`clang++` builds and `dpdk-compile`, but has no ASan, UBSan, or TSan jobs yet (and ASan fails to initialize in Android PRoot).
- **Unprofiled loopback trials:** `bench_feed_handler` loopback runs need alternating poll-first vs. direct-first trials with `perf`/`strace` on an x86-64 host.

## Phased plan

### Phase 1: Hardening, test correctness, and CI
- Add an x86-64 sanitizer matrix in `.github/workflows/native-cxx.yml`:
  - **ASan + UBSan** across the default non-DPDK build/test targets.
  - **TSan** on concurrency tests (`2-waitfree-ringbuffer`, `3-lockfree-message-queue`, and `8-feed-handler` loopback tests).
- Fix `projects/7-branch-prediction/test_branch.cpp` to enforce runtime checks in `Release` builds instead of relying on `assert(...)` alone, eliminating the `NDEBUG` unused-variable warnings and ensuring failures actually fail `ctest`.
- Decide whether `4-numa-optimization` stays in scope: if yes, fix ownership/lifetimes and gate tests cleanly on `libnuma` and multi-node topology; if not, archive it explicitly rather than carrying an unmaintained module.

### Phase 2: Measure and trim order-book hot-path overhead
- Profile and count allocations in `1-cache-optimized-orderbook` under a reproducible `bench_orderbook` workload before changing data structures.
- Define capacity, full-table, deletion, and probe policies before replacing `std::unordered_map` with a bounded open-addressed or intrusive ID table.
- Replace allocating `std::vector` trade returns with a caller-owned output span/buffer or bounded callback.
- Evaluate a price-level bitset or hierarchical summary for best-bid/ask lookup only if profiling shows the `O(levels)` scan matters for the target price range and update mix.

### Phase 3: Feed-to-book replay integration
- Add an integration/replay target connecting `8-feed-handler` (parser and sequence tracker) -> `2-waitfree-ringbuffer` -> `1-cache-optimized-orderbook`.
- Define gap/drop semantics at the replay boundary and test normal, missing-sequence, duplicate, and out-of-order `MDP1` streams.
- Report decode, ring handoff, and book-apply latency separately from loopback socket transport.

### Phase 4: Controlled x86-64 profiling and DPDK comparison
- On an x86-64 Linux host with `perf`/`strace`, run alternating poll-first vs. direct-first `bench_feed_handler` trials before considering `recvmmsg` batching or wait-loop changes.
- Only on a provisioned NIC host (hugepages, VFIO/IOMMU, isolated cores, documented topology), compare kernel UDP vs. DPDK RX over identical packet bursts and timestamp bounds.
