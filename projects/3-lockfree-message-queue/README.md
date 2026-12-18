# Bounded MPMC Message Queue

## Purpose and design

This component carries fixed-maximum-size byte messages and an associated
steady-clock timestamp between multiple producers and consumers. The old linked
Michael–Scott-style queue and free list were removed from the active
implementation because they did not compile and could not safely reclaim nodes
without an ABA-safe reclamation scheme.

The replacement, BoundedMessageQueue, wraps the tested BoundedRingBuffer from
project 2. It uses exactly POOL_SIZE slots, including for non-power-of-two
capacities. The ring uses a bit mask for power-of-two capacities and modulo
indexing otherwise. A single ring is allocated during queue construction; the
queue hot path does not allocate.

The original LockFreeMessageQueue name remains as a compatibility alias. The
implementation uses CAS and per-slot sequence numbers, but does not claim
formal lock-free progress when a thread is suspended after reserving a queue
position.

## API and safety

- enqueue rejects oversized messages and null pointers with nonzero length.
- enqueue copies only the supplied payload length and records that length.
- dequeue writes the actual payload length and timestamp.
- The capacity-aware dequeue overload checks the destination before consuming.
  It requires a destination at least MESSAGE_SIZE bytes long. The old overload
  remains and assumes that full buffer size.
- A failed dequeue due to an undersized buffer leaves the message queued.
- approximate_size is a concurrent snapshot and can include an in-flight
  reservation.

The message wrapper currently moves a fixed-size std::array through the ring.
At the source level, enqueue copies input bytes into a local Message and then
moves that Message into a slot; dequeue moves it into a local object and copies
the payload to the caller. The compiler may lower aggregate moves differently,
so inspect generated code before treating this as an exact copy count. A future
hot-path improvement could expose a safe reservation/commit API that writes
directly into a claimed slot or use fixed-size typed market-data records.

## Tests

The tests cover exact payload lengths, timestamps, zero-length messages,
invalid input, undersized output buffers, full/empty behavior, exact capacity,
FIFO reuse, source compatibility, and concurrent MPMC integrity with unique
message IDs. Checks do not depend on assert and remain active in Release builds.

Build and run from the repository root:

    cmake -S . -B build
    cmake --build build --target test_queue
    ctest --test-dir build --output-on-failure -R queue_tests

## Benchmark methodology

bench_queue runs three trials for both 1 producer/1 consumer and 2 producers/2
consumers. Each message carries 256 payload bytes; queue capacity is 4096.
Throughput is total messages divided by wall time. It reports median trial
throughput, enqueue-offer latency, and producer-timestamp-to-consumer latency.
The latter includes producer backpressure, queueing, and scheduler delay.
Thread creation is excluded, while clock reads and retry yields are included.
Threads are not pinned, CPU frequency is not controlled, and hardware counters
are not collected. Results describe this instrumented harness on the current
host.

Run `python3 scripts/benchmark_suite.py` after building to execute the
unpinned baseline, pinned-affinity variant, and isolated-CPU variant when the
kernel exposes eligible isolated CPUs. Missing isolation support is reported
as a skip. `--modes baseline,pinned` explicitly omits the isolation attempt.

By default, the benchmark leaves worker placement to the OS scheduler. On
Linux, optional affinity can be requested with `HFT_BENCH_CPUS`, for example:

    HFT_BENCH_CPUS=4,5,6,7 ./build/projects/3-lockfree-message-queue/bench_queue

The queue benchmark maps producer workers first, then consumers; it needs four
distinct CPU IDs because it runs up to four workers. The process reports the
requested mapping and fails if the OS refuses it. On Android/PRoot, only CPUs in
the process's allowed affinity mask can be selected. Affinity pins threads but
does not reserve CPUs, move interrupts, or provide exclusive isolation. Choose
CPU IDs based on the actual device topology; heterogeneous mobile cores can
make arbitrary pinning slower.

## Industry context and interpretation

### Recorded host run

On GCC 14.2.0, Linux 6.17.0-PRoot-Distro, aarch64 (8 reported hardware
threads), the checked-in harness measured 0.96 million messages/s median at
1P/1C and 1.65 million messages/s at 2P/2C. For 1P/1C, enqueue offer latency
was p50/p99/p99.9 703/1172/1524 ns and producer timestamp-to-consumer latency
was 742/1602/83711 ns. At 2P/2C these were 781/1289/1836 ns and
742/3086/107226 ns. Three trials were used, each with 100,000 messages per
producer. The long tails are consistent with scheduling and runtime noise; this
measurement does not isolate the queue's intrinsic latency.

LMAX publishes a 1P/1C unicast result of about 160.4 million operations/s for
Disruptor 4 on an AMD EPYC 9374F, Linux 5.4.277, and OpenJDK 11. Its table also
reports about 20.9 million operations/s for Java ArrayBlockingQueue on that
host. This is a useful scale reference, not an apples-to-apples target: it is a
Java event-ring design, the workload and payload movement differ, and those
results come from different hardware and runtime conditions. The same LMAX
page describes older tests processing 500 million messages and taking the best
of three runs, with no CPU binding. See the [LMAX performance results](https://lmax-exchange.github.io/disruptor/disruptor.html).

Folly's ProducerConsumerQueue is explicitly SPSC, preallocates its cells, and
offers a front-pointer API that lets a consumer process a value in place before
popping it. That removes a payload move and avoids MPMC coordination, so it is a
better design reference for a one-producer/one-consumer feed path than this
MPMC wrapper. It does not publish a directly comparable number in its [queue
documentation](https://github.com/facebook/folly/blob/main/folly/docs/ProducerConsumerQueue.md).

DPDK documents a polling-oriented runtime and a lockless ring supporting both
single- and multi-producer/consumer modes. Production fast paths often dedicate
threads/cores and avoid sharing data structures where possible. Our host run
does not pin threads and runs under PRoot, so scheduler and instrumentation
costs are material. See the [DPDK thread-safety guide](https://doc.dpdk.org/guides/prog_guide/thread_safety.html).

If local throughput is below those references, first compare equivalent
conditions: same producer/consumer topology, payload size, batching, compiler,
CPU, affinity, and measurement method. Then investigate specific costs:

1. Pin threads to separate physical cores and rerun outside PRoot.
2. Run optimized builds and collect repeated trials with warmup.
3. Measure a direct SPSC path separately; the MPMC path performs CAS
   reservation even with one producer and one consumer.
4. Batch enqueue/dequeue to amortize sequence and timestamp overhead.
5. Profile the message copies and consider direct slot construction or typed
   records if payload copies dominate.
6. Measure the shared cache-line traffic around reservation counters and
   per-slot sequence values with perf counters.
7. Compare the MPMC queue against a mutex queue under low contention; lock-free
   algorithms are not universally faster.

These results are substantially below LMAX's published number. That gap is not
a direct implementation comparison: LMAX used an AMD EPYC 9374F and Java
Disruptor, while this run used aarch64 under PRoot, an MPMC API, 256-byte
payloads, clock reads on each message, no CPU affinity, and a short three-trial
run. To move toward a high-performance feed path, first benchmark a dedicated
SPSC API with the same payload and hardware, pin producer and consumer to
separate physical cores, run outside PRoot, and add a batched/in-place API to
reduce atomic reservations and payload copies. Profile with hardware counters
before changing cache layout or memory ordering; benchmark any change against
the same baseline. These are improvement hypotheses, not measured speedups.

## Engineering lesson: queue reclamation and CAS

The initial linked queue combined node reuse, atomic publication, and
reclamation. Reusing a node while another thread can still observe it creates
an ABA and lifetime problem; changing compare-exchange expected arguments or
success/failure memory orders to make the code compile does not solve that
algorithmic problem. The replacement uses fixed slots with sequence numbers,
which make each slot's ownership phase explicit and remove dynamic node
reclamation. Release publication and acquire observation protect payload
lifetime, while relaxed CAS only reserves unique positions. The trade-off is
that a producer suspended after reservation can hold up FIFO progress, so this
is not advertised as formally lock-free.

When reviewing similar code, ask: who owns a slot at each transition, when is
the payload lifetime begun/ended, what does a stalled thread block, and do
CAS success and failure orders satisfy the language rules? Validate not just
compilation but full/empty boundaries, reuse, multiple producers/consumers,
sanitizers, and the progress guarantee you actually claim.

For HFT interviews, be ready to explain safe slot reuse, release/acquire
publication, the exact capacity bound, why a stalled reservation can block
FIFO consumers, why SPSC can avoid CAS, and how you would design a benchmark
that separates queue cost from clock, scheduler, and payload-copy costs.
