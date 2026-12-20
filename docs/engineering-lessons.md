# Engineering lessons

This log records concrete defects and experiments from the native systems work.
Each entry separates measured evidence from reasoning that still needs profiling.

## C++20 random permutation portability

- **Symptom:** The full build failed with Clang 21 because `std::random_shuffle`
  is not present.
- **Root cause:** The cache experiment used an algorithm removed from the C++
  standard library in C++17. GCC 14 had already warned about its deprecation.
- **Evidence:** Clang 21 failed in `projects/6-cache-optimization/cache.hpp`;
  the portable AArch64 GCC build had not made this source failure obvious.
- **Correction:** Use `std::shuffle` with a local `std::mt19937` and an explicit
  default seed. This avoids shared global random state and makes a run
  reproducible for a given standard-library implementation.
- **Trade-off:** A fixed seed is appropriate for a controlled access-pattern
  experiment, but it is not a cryptographic source of randomness and the exact
  permutation is not guaranteed to match across standard libraries.
- **Validation:** Instantiate and execute `RandomAccessor` in the cache test;
  build the full project with GCC 14.2 and Clang 21 and run the CTest suite.
- **Follow-up questions:** Why does `std::shuffle` need a generator? What does
  the seed make reproducible, and what can still differ across platforms?

## UDP receive timeout accounting

- **Symptom:** Repeated receive attempts could restart the caller's timeout.
- **Root cause:** The monotonic deadline was created inside the retry loop.
  If readiness raced with another receive or `recvmsg` was interrupted, a
  retry could begin a fresh wait interval.
- **Evidence:** Source review showed the deadline initialization inside the
  outer loop. Existing tests covered an empty-socket timeout and loopback
  delivery; they did not force a readiness race.
- **Correction:** Calculate one `steady_clock` deadline per `receive` call and
  reuse it across receive and poll retries.
- **Trade-off:** A monotonic-clock read is added once per call. The wait remains
  poll-based and the nonblocking receive attempt remains the fast path.
- **Validation:** Full GCC and Clang builds and 6/6 CTest tests passed; the
  feed-handler test also passed under UndefinedBehaviorSanitizer. No dedicated
  deterministic race-injection test exists yet.
- **Follow-up questions:** Why use a monotonic clock for a timeout? How should
  `EINTR` affect a bounded wait? What race exists between readiness and
  consuming a datagram?

## Loopback receive benchmark interpretation

- **Symptom:** One comparison suggested that the direct nonblocking receive
  path regressed throughput and tail latency compared with poll-before-receive.
- **Evidence:** Three current 10,000-message runs measured 23.6k, 26.6k, and
  27.6k decoded messages/s. Their median p50/p99/p99.9 were 66.8 us, 598.7 us,
  and 1.11 ms. Every run decoded all messages. The old poll-first baseline is
  only one earlier sample: 23.4k/s and 86.0/607.7/926.6 us at p50/p99/p99.9.
- **Interpretation:** These are not controlled matched trials. The throughput
  and tail differences do not establish causality or a performance win. The
  phone scheduler, heterogeneous core selection, frequency and thermal state,
  timestamping, socket syscalls, and loopback scheduling can all contribute.
  `taskset` was present; `strace`, `perf`, and `numactl` were not found.
- **Measurement boundary:** The message timestamp is captured before encoding
  and `sendto`; the receiver timestamp is taken after decode. This includes
  encoding, socket submission, the kernel loopback path, scheduling, receive,
  decode, and clock reads. It is not wire or NIC latency.
- **Next experiment:** Repeat matched poll-first/direct-first trials in
  alternating order, preserve the same build and payload, and use syscall
  tracing or profiling on a capable host. Also measure parser-only and batched
  receive paths separately before comparing with production feed-handler
  figures. Any batching or kernel-bypass change should be justified by those
  profiles.

## Sanitizer environment limitation

AddressSanitizer built but could not start in Android PRoot: its allocator
reported an address-space initialization CHECK before the test ran. This is an
environment limitation, not evidence of a source defect. UndefinedBehaviorSanitizer
ran successfully for the feed-handler test. Recheck AddressSanitizer on a
supported x86-64 Linux runner.

## Runtime checks in timer and cache tests

- **Symptom:** `projects/5-latency-timer/test_timer.cpp` and
  `projects/6-cache-optimization/test_cache.cpp` relied on
  `assert(...)` for their invariant checks.
- **Root cause:** `assert` is compiled out under `Release`
  (`-DNDEBUG`), so those checks would not fail the test in release
  builds.
- **Evidence:** A repo-wide grep found `assert(` only in those two
  files; `EVOLUTION_PLAN.md` listed this as a current gap.
- **Correction:** Replaced the `assert` calls with a local
  `check(bool, const char*)` helper (print to `std::cerr`, then
  `std::exit(1)`), matching the pattern already used in
  `projects/7-branch-prediction/test_branch.cpp`. Additionally, the
  shared tick-to-trade contract structs
  (`MarketDataMessage`, `MarketDataEvent`, `OrderEvent`,
  `ExecutionRecord`, `Position`, `OrderRecord`) now carry
  `static_assert(std::is_standard_layout_v<...>)` in
  `include/hft/tick2trade/types.hpp`, so their layout claims are
  enforced by the compiler.
- **Trade-off:** The `check` helper adds a branch and a failure path,
  but it never fires on passing inputs; the message strings are
  compile-time constants.
- **Validation:** Full build plus ctest (8/8) passed; `test_cache`
  ran green; `test_timer.cpp` was syntax-checked with
  `g++ -std=c++20 -fsyntax-only` (project 5 is skipped in this
  environment because `CMAKE_SYSTEM_PROCESSOR` is not x86_64).
- **Follow-up questions:** Should the remaining test files adopt the
  same `check()` pattern? Is `is_standard_layout_v` the right guard
  for the t2t contract structs?

## Bounded ID index and caller-owned match output

- **Symptom:** The order book used a `std::unordered_map` for ID lookup
  (allocating hash nodes on insert) and `match_market_order` allocated
  a return `std::vector<Trade>` on every call.
- **Root cause:** Both allocations happened on the hot path: ID index
  insertion and trade production.
- **Evidence:** `EVOLUTION_PLAN.md` listed this under Phase 2 gaps;
  `bench_orderbook` and the order book tests exercise add/cancel/match
  heavily.
- **Correction:** Replaced the unordered map with `BoundedIdIndex`
  (open addressing, linear probing, tombstones for cancelled/filled
  IDs). `match_market_order` now takes `std::vector<Trade>& out`,
  appends the call's trades to it, and returns the count; the book
  history (`get_trades()`) still records all trades.
- **Trade-off:** Tombstones reduce the number of usable slots and
  degrade lookup slightly as the table fills; probe loops are bounded
  by the table size. The best bid/ask scan remains O(number of
  price levels) until profiling justifies a summary structure.
- **Validation:** `test_orderbook` (updated for the new match API)
  passes; `bench_orderbook` builds; full ctest suite passes.
- **Follow-up questions:** Should the ID table use robin-hood style
  clustering or backward-shift deletion instead of tombstones? Is
  the best-bid/ask scan justified to stay O(levels)?

## Best bid/ask scan cost

- **Symptom:** `best_bid()`/`best_ask()` in `1-cache-optimized-orderbook` scan price levels linearly, so their cost depends on where the best level sits in the 10 001-level price grid.
- **Evidence:** Standalone benchmark (steady_clock, N=100000, one order per side at the extreme prices): best bid at max price p50≈273ns/p99≈1055ns; best bid at min price p50≈7304ns/p99≈8281ns. best ask is symmetric.
- **Interpretation:** When the top of book is near the grid edge, the scan is ~sub-microsecond; when the best level is at the opposite extreme, each call costs ~7 µs. The O(number of levels) scan matters for states where the best level is at the far end.
- **Follow-up:** The Phase 2 remaining item stands: evaluate a price-level bitset or hierarchical summary for best-bid/ask lookup only if this measurement shows the scan matters for the target price range and update mix.
