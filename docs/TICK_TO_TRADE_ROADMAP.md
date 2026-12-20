# TICK_TO_TRADE Roadmap

This roadmap tracks the `TICK_TO_TRADE_TASK.md` specification for the
end-to-end low-latency trading system, maintained in the `hft-cpp`
repository on branch `feature/tick-to-trade`.

## Repository assessment (completed)

- Inspected `~/projects`: `hft-cpp`, `dev-workbench`, `private-wealth-structures`.
- The existing HFT/C++ repository is `hft-cpp`
  (branch `fix/gm-numa-module`, clean working tree).
- Reusable components found in `hft-cpp`:
  - `projects/8-feed-handler`: MDP1 wire encode/decode
    (`feed_protocol.hpp`) and the modular sequence tracker
    (`sequence_tracker.hpp`). These are header-only and can be reused
    directly.
  - `projects/2-waitfree-ringbuffer`: bounded ring buffer with SPSC/MPMC
    APIs (candidate for later concurrency work).
  - `projects/1-cache-optimized-orderbook`: order book with a bounded
    node pool; useful design reference, but it lacks modification support
    and its API is oriented to market-order matching only.
- Baseline build and tests of the existing repository pass
  (6/6 test targets: orderbook, ringbuffer, queue, cache, branch,
  feed handler).

## Architecture

Target layout inside the repository:

```text
hft-cpp/
├── projects/            # existing experiments (kept unchanged)
├── tick-to-trade/       # new integrated TICK_TO_TRADE system
│   ├── CMakeLists.txt
│   ├── include/hft/tick2trade/types.hpp   # shared types, config, events
│   ├── src/                                # component headers (header-only for now)
│   │   market_data.hpp   # simulator + sequence/issue classification
│   │   order_book.hpp    # limit order book
│   │   market_state.hpp  # best bid/ask, mid, spread, last trade, depth, rolling stats
│   │   strategy.hpp      # market making, momentum
│   │   risk.hpp          # pre-trade risk checks
│   │   oms.hpp          # order lifecycle
│   │   execution.hpp    # execution gateway + exchange simulator
│   │   positions.hpp    # positions and P&L
│   │   engine.hpp       # end-to-end engine wiring
│   │   main.cpp         # CLI
│   └── tests/           # unit, integration, e2e, stress, edge-case tests
└── docs/TICK_TO_TRADE_ROADMAP.md
```

Design decisions:

- Deterministic, single-threaded baseline first (spec section 11).
  Concurrency (SPSC ring buffer reuse, atomics, NUMA) is future work.
- Minimal external dependencies; only the standard library plus the
  reused MDP1 feed protocol/sequence tracker headers.
- Core trading engine is C++ (requirement).
- Reuse the existing MDP1 decoder and sequence tracker instead of
  duplicating wire handling. The order book is re-implemented with
  modification/cancellation support because the existing project 1
  book lacks it; its pool/FIFO design is the starting point.

## Status

### Completed

- Repository assessment and baseline build/test (existing code intact).
- Feature branch `feature/tick-to-trade` created from
  `fix/gm-numa-module`; existing work and branches preserved.
- Existing projects 1-8 build and pass tests unchanged.
- Scaffolding of the `tick-to-trade` system: root CMake wiring,
  shared types contract (`include/hft/tick2trade/types.hpp`), test
  harness.
- Market data simulator and feed/sequence issue handling
  (`src/market_data.hpp`): deterministic simulator
  (`MarketDataSimulator`), conversion to/from the MDP1 wire message,
  and sequence classification (missing, duplicate, out-of-order)
  via the reused sequence tracker. Unit tests:
  `tick_market_data_tests`, `tick_types_tests`.
- Learning goals and curriculum alignment audit
  (`docs/LEARNING_GOALS_ALIGNMENT.md`): alignment of the repository
  with HFT University, GetCracked.io, and the Low Latency System
  requirements, plus current gaps and status.

### Outstanding

- Order book (add/modify/cancel, match, best bid/ask, depth, snapshot).
- Market state and strategy.
- Risk management (qty, position, notional, price deviation, duplicate
  order protection).
- OMS order lifecycle.
- Execution gateway and exchange simulator (acks, rejections,
  partial/full fills, cancels, simulated latency).
- Positions, P&L, end-to-end engine and CLI.
- Tests: unit, integration, e2e, lifecycle, risk rejection, replay,
  stress, high-volume, multi-instrument, edge cases.
- Benchmarks and low-latency investigation; concurrency phase.

## Low-hanging fruit

- Deduplicate the `check(bool, const char*)` test helper across
  `projects/7-branch-prediction/test_branch.cpp`,
  `projects/6-cache-optimization/test_cache.cpp`,
  `projects/5-latency-timer/test_timer.cpp`,
  `projects/1-cache-optimized-orderbook/test_orderbook.cpp`, and
  the tick-to-trade tests (currently duplicated).
- Add messages to the `static_assert(std::is_standard_layout_v<...>)`
  checks in `tick-to-trade/include/hft/tick2trade/types.hpp`.

## Next step

Implement the order book (phase 4): limit order book with add,
modify, cancel, match, best bid/ask, depth and snapshot.
