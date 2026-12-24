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
- **Order-book best bid/ask scan:** `1-cache-optimized-orderbook` still scans `O(number of levels)` for best bid/ask.
- **Project 4 (`4-numa-optimization`):** Opt-in (`HFT_CPP_BUILD_NUMA_EXPERIMENT=ON`) and covered by the `numa-check` CI job; local validation still requires `libnuma`.
- **Sanitizer CI coverage:** `.github/workflows/native-cxx.yml` has ASan + UBSan and TSan jobs (concurrency tests: ring buffer, message queue, feed handler loopback). ASan still cannot initialize in Android PRoot, so ASan validation is x86-runner-only.
- **Unprofiled loopback trials:** `bench_feed_handler` loopback runs need alternating poll-first vs. direct-first trials with `perf`/`strace` on an x86-64 host.

## Low-hanging fruit

Completed:
- Deduplicated the `check(bool, const char*)` / `require(bool, const char*)`
  test helpers across `projects/1-cache-optimized-orderbook/test_orderbook.cpp`,
  `projects/2-waitfree-ringbuffer/test_ringbuffer.cpp`,
  `projects/3-lockfree-message-queue/test_queue.cpp`,
  `projects/4-numa-optimization/test_numa.cpp`,
  `projects/5-latency-timer/test_timer.cpp`,
  `projects/6-cache-optimization/test_cache.cpp`,
  `projects/7-branch-prediction/test_branch.cpp`, and
  `projects/8-feed-handler/test_feed_handler.cpp` into `include/hft/test_check.hpp`
  (`tick-to-trade/tests/` already shares `tick-to-trade/tests/test_check.hpp`).
- Added descriptive messages to the `static_assert(std::is_standard_layout_v<...>)`
  checks in `tick-to-trade/include/hft/tick2trade/types.hpp`.

## Phased plan

### Phase 1: Hardening, test correctness, and CI

Completed:
- x86-64 sanitizer matrix in `.github/workflows/native-cxx.yml`: ASan + UBSan across the default non-DPDK build/test targets, TSan on concurrency tests (`2-waitfree-ringbuffer`, `3-lockfree-message-queue`, and `8-feed-handler` loopback tests).
- `projects/7-branch-prediction/test_branch.cpp` enforces runtime checks in `Release` builds (it uses `check()` with `std::exit`, not `assert(...)`); `projects/5-latency-timer/test_timer.cpp` and `projects/6-cache-optimization/test_cache.cpp` were converted the same way.
- `4-numa-optimization` stays in scope, opt-in via `HFT_CPP_BUILD_NUMA_EXPERIMENT=ON`, covered by the `numa-check` CI job.

### Phase 2: Measure and trim order-book hot-path overhead

Completed:
- Replaced the `std::unordered_map` ID index with a bounded open-addressed table (linear probing with tombstones) in `projects/1-cache-optimized-orderbook/orderbook.hpp`.
- `match_market_order` now appends trades to a caller-provided output vector instead of allocating a return vector.

Remaining:
- Evaluate a price-level bitset or hierarchical summary for best-bid/ask lookup only if profiling shows the `O(levels)` scan matters for the target price range and update mix. Measured with a standalone benchmark (N=100000): best bid/ask at the grid edge ≈273ns/p50 vs ≈7304ns/p50 at the opposite extreme (~25,000x worse).

### Phase 3: Feed-to-book replay integration
- Add an integration/replay target connecting `8-feed-handler` (parser and sequence tracker) -> `2-waitfree-ringbuffer` -> `1-cache-optimized-orderbook`.
- Define gap/drop semantics at the replay boundary and test normal, missing-sequence, duplicate, and out-of-order `MDP1` streams.
- Report decode, ring handoff, and book-apply latency separately from loopback socket transport.

### Phase 4: Controlled x86-64 profiling and DPDK comparison
- On an x86-64 Linux host with `perf`/`strace`, run alternating poll-first vs. direct-first `bench_feed_handler` trials before considering `recvmmsg` batching or wait-loop changes.
- Only on a provisioned NIC host (hugepages, VFIO/IOMMU, isolated cores, documented topology), compare kernel UDP vs. DPDK RX over identical packet bursts and timestamp bounds.
