# Bounded SPSC and MPMC Ring Buffer

This experiment provides a fixed-capacity BoundedRingBuffer with two
separate usage modes: a single-producer/single-consumer path and a bounded
multi-producer/multi-consumer path. The old WaitFreeRingBuffer type name remains
as a source-compatibility alias. Use one mode per instance; do not call
reset() while any producer or consumer is active.

## Design

Each slot owns an std::optional<T> and an atomic sequence number. The sequence
number distinguishes an unused slot from a published value and from a slot
released for the next ring cycle. The queue uses all SIZE slots.

For SPSC, the producer checks its slot, constructs the payload, then publishes
the slot sequence with a release store. The consumer observes that sequence
with an acquire load, moves the payload out, destroys the in-slot object, then
releases the slot for reuse. There are no compare-and-swap retry loops in either
SPSC operation. This algorithm is wait-free at the queue algorithm level when
the selected atomics are lock-free; the C++ standard does not guarantee that
atomic<uint64_t> is lock-free on every target.

The MPMC path reserves positions with compare-and-swap and uses the same
per-slot sequence handoff. It is not wait-free; a thread preempted after a
reservation can block FIFO consumers at that position, so this implementation
does not claim formal lock-free progress under arbitrary thread suspension.
Payload construction
must be non-throwing after position reservation, and payload move assignment
must be non-throwing for pop operations. approximate_size() can include
reserved but unpublished operations.

## Memory and concurrency

- The queue allocates its slot array as part of the queue object. It does not
  allocate on push or pop, though T itself may allocate.
- std::optional<T> manages payload lifetime; T need not be default
  constructible.
- A failed push does not move from its argument because the slot is checked
  before payload construction.
- Enqueue and dequeue positions are separated by 64-byte alignment to reduce
  false sharing on common x86-64 systems. Cache-line sizes vary by hardware.
- SPSC and MPMC calls must not be mixed or used concurrently on the same object.
  Destruction and reset also require external quiescence.

A mutex-protected queue is simpler and may perform better under low contention.
A one-empty-slot ring can simplify full/empty detection but reduces usable
capacity. Raw uninitialized storage can reduce per-slot overhead for some
payloads, at the cost of more complex object-lifetime management.

## Build and test

From this directory:

    cmake -S . -B /tmp/hft-ringbuffer-build
    cmake --build /tmp/hft-ringbuffer-build
    ctest --test-dir /tmp/hft-ringbuffer-build --output-on-failure
    /tmp/hft-ringbuffer-build/bench_ringbuffer

The tests cover full and empty boundaries, FIFO order, wraparound, move-only
payloads, and concurrent MPMC integrity without assert side effects.

## Benchmark

The benchmark reports message throughput and p50, p99, and p99.9 producer-to-
consumer latency using steady_clock, plus compiler, kernel, machine, and
hardware-thread information. It is an instrumented microbenchmark: reading the
clock per message adds overhead, and it does not pin threads, control CPU
frequency, collect hardware counters, or isolate a core. Treat its output as a
measurement of this test harness on the current host, not a portable
performance claim. No baseline is asserted in tests.

The release/acquire slot handoff protects payload publication and reuse.
Per-slot sequence values handle wraparound and distinguish slot states;
power-of-two capacities use mask indexing while other capacities use modulo.
The SPSC path avoids CAS, whereas MPMC reservation uses CAS and can stall FIFO
progress if a reserving thread is suspended. Cache-line alignment reduces one
common source of false sharing but is hardware-dependent. Production latency
claims require controlled placement, clock and scheduler characterization, and
repeatable measurements.

Thread placement is unpinned by default. On Linux, optionally run
`HFT_BENCH_CPUS=4,5 ./build/projects/2-waitfree-ringbuffer/bench_ringbuffer`
to request producer/consumer affinity. The mapping is printed, and a rejected
request is reported as an error. Affinity does not reserve CPUs or isolate
interrupts. On mobile/PRoot, available CPU IDs depend on the process affinity
mask; keep the unpinned run as the portable baseline.
