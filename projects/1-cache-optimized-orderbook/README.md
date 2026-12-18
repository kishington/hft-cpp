# Fixed-Range Order Book

## Purpose

This experiment models a price-time-priority order book for integer prices in
the inclusive range 100.00 to 200.00, represented in cents. It supports limit
order insertion, cancellation by order ID, top-of-book queries, displayed
quantity by price, and market-order sweeps.

## Data structure

The price grid has a fixed array-like vector of levels per side. Orders live in
a bounded node pool allocated once by the constructor. Each level holds the
head and tail of a doubly linked FIFO list, represented by pool indexes rather
than pointers. An ID index maps each live order ID to its pool slot.

This reduces the original roughly 320 MB inline object to a small price grid
plus a configurable pool (100,000 orders by default), avoiding a huge stack
allocation. Adds and cancellations do not allocate order nodes. The unordered
ID index allocates hash nodes on insertion, and matching returns and records
trade vectors that may allocate; this is not yet a zero-allocation hot path.

## Complexity and trade-offs

- Price-level lookup and displayed-size query: O(1).
- Add: average O(1) ID insertion plus O(1) FIFO append; hash-table insertion
  may allocate.
- Cancel by ID: average O(1) hash lookup plus O(1) unlink.
- Market-order sweep: O(number of price levels visited + orders filled).
- Best bid/ask: O(number of price levels), since this version scans the grid.
- Memory is bounded by the configured order pool and price range.
- Integer-cent prices avoid floating-point comparison ambiguity.
- Out-of-range prices, negative IDs, nonpositive quantities, duplicate IDs,
  and pool exhaustion return false without changing the book.

An intrusive list per level preserves FIFO and supports O(1) cancellation with
prev/next indexes. A heap node per order would simplify ownership but increase
allocation and pointer-chasing costs. A tree supports unbounded prices but
adds comparisons and node allocation. A bitmap or hierarchical index could
reduce best-price scans, but should be justified with measurements first.

## Build and test

From the repository root:

    cmake -S . -B build
    cmake --build build --target test_orderbook
    ctest --test-dir build --output-on-failure -R orderbook_tests

The tests cover validation, pool boundaries, duplicate IDs, cancellation,
same-price FIFO, price priority, partial fills, market sweeps, and pool reuse.

## Benchmark

The benchmark reports per-operation latency percentiles and throughput for
insertion, cancellation, and a replenished market-order workload. It uses
steady_clock and prints compiler, kernel, machine, and hardware-thread
information. Clock reads are inside each measured operation; order-ID hash
insertion and trade-vector/log allocation are included in these API timings.
There is no CPU pinning, frequency control, warmup study, or hardware-counter
collection, so results are host- and harness-dependent. The benchmark is
diagnostic and does not establish a portable latency target.

## Memory and interviewer discussion

The pool owns all order nodes and the book owns its indexes and trade history
through RAII containers. Pool slots are reused by index; no raw node pointers
escape the class. The price grid is contiguous, while orders at one level are
linked in insertion order. This avoids shifting on cancellation at the cost of
extra indexes and dependent loads.

Be prepared to explain why the ID map is average O(1), why best-price scans are
not O(1), how FIFO is maintained, how pool exhaustion is reported, what happens
when matching output allocation fails, and how a bitmap or intrusive hash
index could change the memory/latency trade-off.
