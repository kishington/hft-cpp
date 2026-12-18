# HFT C++ Systems Experiments

A collection of focused C++20 systems-programming experiments. Each project
keeps its implementation, tests, benchmark, and design notes together.

## Projects

1. Cache-oriented order book
2. Bounded SPSC/MPMC ring buffer
3. Bounded MPMC message queue
4. NUMA allocation and affinity (deferred: ownership and platform issues remain)
5. RDTSC latency timer (x86-specific)
6. Cache access and prefetch experiments
7. Branch prediction and data layout examples

The source and Git history for every experiment are preserved. The default
build includes the order book, bounded ring and message queues, cache, and
branch-prediction projects. The NUMA experiment remains excluded pending repairs.
The timer is included only on x86 targets.

## Repository structure

- `projects/` contains the focused native experiments. Each project directory
  keeps its implementation, tests, benchmark, and design notes together.
- `projects/common/` contains shared benchmark support such as thread affinity.
- `CMakeLists.txt` and the project-level CMake files define the native builds
  and test targets.
- `scripts/benchmark_suite.py` runs benchmark placement modes and reports
  unavailable host capabilities.
- `docs/` records benchmark environments and their limitations.
- `.github/workflows/` builds and tests the projects with GCC and Clang.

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
unavailable modes. Kernel-bypass mode is skipped until a packet/feed-handler
benchmark target exists. Use `--modes baseline,pinned` to limit the suite.

## Deferred work

The original linked-node queue design was replaced with a bounded message
queue backed by the ring-buffer implementation. Its history remains available
in Git. The NUMA experiment is deferred because its ownership and platform
handling need repair. The next milestone is a market-data message parser and a
replay workload that can compare queue throughput and end-to-end latency using
realistic update distributions.
