# Learning Goals and Curriculum Alignment Audit

This document records the audit of the `hft-cpp` repository against the
learning goals and technical topics published by HFT University
(`hftuniversity.com`), GetCracked.io, Low Latency System
(`lowlatencysystem.com`), and the "Low Latency System"
requirements of `TICK_TO_TRADE_TASK.md` (spec sections 11 and 12). It also
records how the extracted site knowledge relates to the current code
state, which gaps remain, and the current alignment status.

## 1. Sources and extracted knowledge

### 1.1 HFT University

- **C++ Basics for Trading Systems** syllabus (subset a desk actually
  uses): core language (values/types/constants, functions, arrays,
  vectors, strings, pointers/references), struct layout (padding,
  `static_assert`), templates vs virtual (zero-overhead
  polymorphism), memory (stack/heap, ownership, leak detection with
  sanitizers).
- **Latency challenges** (current list of 20, by engineers from production
  trading systems):
  - Best Price Tracker (high-performance limit order book)
  - Multi-Symbol Order Book (queue position tracking, venue interaction)
  - Event Scheduler (millions of pending events; No Cancel variant)
  - Ring Buffer (SPSC)
  - Seqlock (one writer, multiple readers, no blocking)
  - String Map (string keys up to 16 chars, uint32 values)
  - Ticker Lookup (fastest ticker symbol lookup table)
  - FIX Parser (high-performance FIX protocol parser for order messages)
  - FIX Encoder (high-performance FIX message encoder for order entry)
  - Rolling Counter (sliding window count)
  - Feed Arbiter (arbitrate redundant UDP multicast feeds)
  - Implied Book (futures exchanges: calendar spreads, butterflies, strips)
  - Build Optimization (flags-only; code frozen)
  - Implied Volatility Solver
  - Monte Carlo Pricer (European, Asian, barrier options)
  - Cross-CCX Ring Buffer (same interface as Ring Buffer, cross-CCX)
  - Build Optimization II (flags-only)
  - Memory Triathlon (custom allocator only)
  - Fast Integer-to-String (`uint64_t` to decimal text)
- **Low Latency Trading Insights** (book): CPU microarchitecture;
  memory hierarchy and caches (prefetching, false sharing); branch
  prediction; compiler mastery (UB as a performance tool, LTO,
  SIMD); concurrency (memory models, lock-free programming, SPSC
  queues at ~18 ns push/pop); system-level (syscall overhead, memory
  allocation, network programming).

### 1.2 GetCracked.io

- Quant coding problems on: measuring L1 cache cold read latency, cache
  line eviction simulation, packet latency tracking, thread-safe
  lock-free SPSC queue, thread-safe order book snapshot, event-driven
  order pipeline, measurement of unknown clock, stream buffer.
- "The C++ round": L1 cache latency, `string_view`/`span` as
  non-owning data structures, `consteval`, `unordered_map`
  inefficiencies (with perf-based improvement).
- Low-latency network protocol topics: presentation-layer
  serialization costs, custom protocol design for low latency,
  versioning utilities.

### 1.3 Low Latency System (TICK_TO_TRADE_TASK.md sections 11 and 12)

Measure and control: memory allocation and object lifetime, cache
locality, false sharing, branch prediction, atomics and memory
ordering, lock-free techniques, SPSC ring buffers, inter-component
communication, batching, CPU affinity, NUMA. Start with a deterministic,
single-threaded baseline; never optimise without measurements.

### 1.4 Low Latency System (lowlatencysystem.com)

A curated resource collection for building low-latency systems,
focused on financial trading. Highlights:

- Tick-to-trade latency (software, FPGA, ASIC tiers), kernel bypass
  (RSS, `SO_REUSEPORT`, NUMA pinning; Onload/ef_v/TCPDirect,
  XLIO; Arista 7130 as the de facto layer-1 platform).
- Linux OS tuning: PREEMPT_RT, CPU isolation, TLB shootdowns,
  perf/eBPF observability.
- Server hardware/CPUs: AMD EPYC 9005, Intel Xeon 6 Latency
  Optimized Mode, core-to-core latency as a selection metric.
- FPGA/hardware acceleration: AMD Alveo UL3524, STAC-T0 record
  (13.9 ns), software vs FPGA vs ASIC framing.
- Time synchronization: PTP (Meta deployment), White Rabbit,
  linuxptp.
- Measurement tools: STAC, sysjitter, cyclictest/rt-tests,
  sockperf, Corvil, c2clat, core-to-core-latency, Google Benchmark.
- C++ teaching material: David Gross, Carl Cook, Timur Doumler,
  SPSC Lock-free FIFO, atomics, lock-free, memory models.
- Java (Disruptor, Chronicle Queue, Aeron) and Rust (Rust vs C++,
  hftbacktest).

## 2. Current repository state (as of this audit)

Projects:
1. Cache-oriented order book (bounded node pool; `std::unordered_map`
   for ID lookup; O(levels) best bid/ask scan; allocating `std::vector`
   trade returns).
2. Bounded SPSC/MPMC ring buffer.
3. Bounded MPMC message queue.
4. NUMA allocation and affinity (opt-in).
5. RDTSC latency timer (x86 only).
6. Cache access and prefetch experiments.
7. Branch prediction and data layout examples.
8. IPv4 UDP feed handler with MDP1 wire codec (36-byte, big-endian),
   allocation-free `std::span` parser, modular sequence tracker,
   RAII UDP receiver; optional DPDK RX (opt-in).

New `tick-to-trade` system (phases 1-3 of the task spec):
- Shared types contract (`hft::t2t`).
- Deterministic market data simulator (`MarketDataSimulator`) with
  sequence numbers, timestamps, seeded price walk, quote/trade kinds.
- Conversion to/from the MDP1 feed message.
- Sequence classification (`Missing`, `Duplicate`, `OutOfOrder`).
- Unit tests (`test_types`, `test_market_data`), registered with ctest.

Docs: `EVOLUTION_PLAN.md` (phased plan), `engineering-lessons.md`
(recorded defects and measurement caveats), `benchmark-environments.md`.

### 2.1 Challenge coverage mapping

Already covered by the current repository (partial):
- Best Price Tracker ≈ project 1 (order book)
- Ring Buffer ≈ project 2 (SPSC ring buffer)

Candidates to add (following the repo's per-project pattern). The list
can be split into smaller, independently deliverable tasks:
- Multi-Symbol Order Book (core; queue position tracking and venue
  interaction can be follow-ups)
- Seqlock
- String Map, Ticker Lookup, Rolling Counter, Fast Integer-to-String
  (each a single-component task)
- FIX Parser, FIX Encoder (separate protocol tasks)
- Cross-CCX Ring Buffer (same interface as Ring Buffer plus cross-CCX)
- Feed Arbiter
- Implied Book
- Build Optimization (I) and Build Optimization II (separate flags-only tasks)
- Memory Triathlon (custom allocator only)

## 3. Alignment assessment

### Well aligned (already covered)
- Integer tick pricing and domain structs (HFT University C++ Basics).
- Deterministic, seeded, single-threaded baseline (spec section 11).
- `std::span` parser and allocation-free wire decode (HFT University:
  custom protocol / low-latency parsing).
- SPSC ring buffer and sequence tracker (lock-free/SPSC topics).
- Bounded node pool order book skeleton (cache/layout topics).
- Opt-in NUMA and x86 RDTSC timer (NUMA/CPU topics).
- Sanitizer CI (UB/ownership topics) and benchmark suite with
  placement modes (measurement-first).

### Partially aligned
- Struct layout: no `static_assert` on order/message struct layout.
- Memory management: ownership is mostly implicit; no explicit
  hot-path allocation policy (no custom allocator, no span-based
  hot-path buffers).
- Concurrency: only SPSC/MPMC baseline; no atomics/`memory_order`,
  seqlock, batching, or integrated affinity.
- Market data: simulator exists, but no end-to-end feed → ring →
  order book replay.

### Missing (highest-priority gaps)
1. Order book hot-path rework (partially done): the `std::unordered_map`
   ID index was replaced with a bounded open-addressed table
   (linear probing with tombstones), and `match_market_order` now
   appends trades to a caller-provided output vector instead of
   allocating a return vector; the O(levels) best bid/ask scan
   remains pending (see EVOLUTION_PLAN Phase 2).
2. End-to-end tick-to-trade pipeline (order book, market state,
   strategy, risk, OMS, execution gateway, positions/P&L, engine,
   CLI) per the task spec phases 4-9.
3. Controlled microbenchmarks: matched poll-first vs direct-first
   trials with perf/strace on x86; per-component latency (parse,
   ring handoff, book apply) and tail percentiles (p99.9).
4. Test categories: e2e, lifecycle, risk rejection, replay, stress,
   high-volume, multi-instrument, edge cases.
5. C++20 depth topics: move semantics, `span` for hot-path buffers
   in the new code, `alignas`, SIMD, branchless hints,
   `consteval`.

### Low-hanging fruit

Completed:
- Deduplicated the `check(bool, const char*)` / `require(bool, const char*)`
  test helpers across `projects/1..8` into `include/hft/test_check.hpp`
  (`tick-to-trade/tests/` already shares `tick-to-trade/tests/test_check.hpp`).
- Added descriptive messages to the `static_assert(std::is_standard_layout_v<...>)`
  checks in `tick-to-trade/include/hft/tick2trade/types.hpp`.

## 4. Improvements to bring the repository into alignment

1. Complete EVOLUTION_PLAN Phase 2 (order book hot path) before new
   phases.
2. Add Phase 3 feed → ring → order book replay with defined
   gap/drop policy.
3. Adopt HFT University C++ Basics practices in new code:
   `static_assert` on struct layout, explicit RAII ownership,
   span over owning containers on hot paths.
4. Use GetCracked-style problems (L1 cache latency, lock-free SPSC,
   `unordered_map` inefficiencies, perf profiling) as the study set
   for microbenchmark work.
5. Keep the measure–profile–change–remeasure loop; record each
   experiment with symptom, baseline, evidence, change, rationale,
   validation.

## 5. Alignment status

Status maintained in this section and in
`TICK_TO_TRADE_ROADMAP.md`.

Per-source status:
- HFT University: partially aligned (C++ Basics subset and the
  Best Price Tracker / Ring Buffer challenges covered; the remaining
  latency challenges are listed in "Missing").
- GetCracked.io: partially aligned (span usage and lock-free SPSC
  patterns adopted; L1 cache / unordered_map / perf study set
  pending).
- Low Latency System (task spec sections 11-12): partially aligned
  (allocation, cache locality, false sharing, branch prediction,
  atomics, lock-free, SPSC ring buffers, batching, CPU affinity,
  NUMA; controlled microbenchmarks still pending).
- lowlatencysystem.com: partially aligned (resource collection
  recorded; no code implemented from it).

Overall: partially aligned. The authoritative breakdown is in
"3. Alignment assessment" (Well aligned / Partially aligned /
Missing). See `TICK_TO_TRADE_ROADMAP.md` for the living status.

## 6. Nice-to-have ideas (parallel work)

- **Test/benchmark pipeline UI:** a small tool that runs the test and
  benchmark targets in one place and visualizes results (pass/fail,
  throughput, latency percentiles), so the full pipeline can be
  observed without manual ctest/bench invocations.
- **Brokerage account integration:** a module to connect to a real
  brokerage (e.g., Interactive Brokers) for end-to-end testing with
  real market data; real-money execution stays out of scope, so
  validation would use simulated data.
- **Parallel "game dev" repository:** a game built with the same C++
  low-latency techniques as the HFT work (cache/layout-aware data
  structures, lock-free patterns, measurement-first benchmarks) that
  can be played, using the techniques as a vehicle.
