# HFT C++ Systems Experiments

Focused C++20 low-latency systems components covering market-data parsing,
lock-free queues, order-book layout, and CPU/cache behavior. Each project keeps
its code, tests, benchmark, and design notes in one place, with the long-term
target of wiring the feed handler, ring buffer, and order book into a repeatable
replay and benchmarking pipeline.

See [architecture context and roadmap](docs/EVOLUTION_PLAN.md) for how the
modules fit together, the context behind recent changes, and upcoming work, and
[engineering lessons](docs/engineering-lessons.md) for recorded fixes and
measurement caveats.

## Projects

1. Cache-oriented order book
2. Bounded SPSC/MPMC ring buffer
3. Bounded MPMC message queue
4. NUMA allocation and affinity (deferred: ownership and platform issues remain)
5. RDTSC latency timer (x86-specific)
6. Cache access and prefetch experiments
7. Branch prediction and data layout examples
8. IPv4 UDP feed handler with optional DPDK RX path

The source and Git history for every experiment are preserved. The default
build includes the order book, bounded ring and message queues, cache,
branch-prediction projects, and the UDP feed handler. The optional DPDK target
is disabled by default. The NUMA experiment remains excluded pending repairs;
the timer is included only on x86 targets.

## Repository structure

```text
.
├── projects/                 # focused native experiments
│   ├── 1-... through 7-.../  # order book, queues, cache and CPU behavior
│   ├── 8-feed-handler/       # kernel UDP receive and market-data parsing
│   └── common/               # shared benchmark support
├── scripts/                  # benchmark orchestration
├── docs/                     # architecture roadmap, lessons, environment notes
├── .github/workflows/        # GCC, Clang, and optional DPDK compile CI
└── CMakeLists.txt            # top-level native build
```

Each numbered project keeps its implementation, tests, benchmark, and design
notes together.

## Build and test

    cmake -S . -B build
    cmake --build build --parallel
    ctest --test-dir build --output-on-failure

The default build uses portable compiler settings. To optimize specifically
for the current host CPU, configure with
-DHFT_CPP_NATIVE_OPTIMIZATION=ON. Such binaries may not run on other CPUs.

## Benchmarks

    cmake --build build --target bench_orderbook bench_ringbuffer bench_queue bench_cache bench_branch
    ./build/projects/1-cache-optimized-orderbook/bench_orderbook
    ./build/projects/2-waitfree-ringbuffer/bench_ringbuffer
    ./build/projects/3-lockfree-message-queue/bench_queue
    ./build/projects/6-cache-optimization/bench_cache
    ./build/projects/7-branch-prediction/bench_branch
    ./build/projects/8-feed-handler/bench_feed_handler
    python3 scripts/benchmark_suite.py

Benchmark results depend on compiler, target CPU, operating system, scheduling,
and instrumentation. Treat sample output as host measurements, not portable
performance claims. See each project README for its methodology and
limitations.

The current mobile/PRoot environment cannot establish x86, NUMA, or kernel
bypass performance. The tested environment, external runner options, and
available tooling are recorded in [benchmark environment notes](docs/benchmark-environments.md).
Direct benchmark binaries leave placement to the scheduler unless
`HFT_BENCH_CPUS` is set. The benchmark suite runs the baseline plus supported
CPU affinity, kernel-isolation, and NUMA placements by default, reporting
unavailable modes. The suite reports kernel-bypass as skipped because DPDK RX
requires explicit NIC provisioning and device ownership. Use
`--modes baseline,pinned` to limit the suite.

## Deferred work

The original linked-node queue design was replaced with a bounded message
queue backed by the ring-buffer implementation. Its history remains available
in Git. The NUMA experiment is deferred because its ownership and platform
handling need repair. The next milestone is to replay a documented market-data
update distribution through the feed parser and order book, then compare the
kernel UDP and DPDK paths on a provisioned network host.
