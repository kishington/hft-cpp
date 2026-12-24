#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

// Shared contract for the TICK_TO_TRADE system.
// All components communicate through these types.

namespace hft::t2t {

using InstrumentId = std::uint32_t;
using OrderId = std::int64_t;
using Price = std::int64_t;
using Quantity = std::int64_t;

enum class Side : std::uint8_t { Buy, Sell };
enum class Action : std::uint8_t { New, Modify, Cancel };
enum class MessageKind : std::uint8_t { Quote, Trade };
enum class FeedIssue : std::uint8_t { None, Missing, Duplicate, OutOfOrder };
enum class StrategyKind : std::uint8_t { MarketMaking, Momentum };
enum class ExecutionStatus : std::uint8_t {
  Filled,
  PartiallyFilled,
  Rejected,
  Cancelled
};
enum class OrderLifecycle : std::uint8_t {
  New,
  PendingAck,
  Acknowledged,
  PartiallyFilled,
  Filled,
  PendingCancellation,
  Cancelled,
  Rejected
};

struct MarketDataMessage {
  MessageKind kind{};
  InstrumentId instrument_id{};
  Price price_ticks{};
  Quantity quantity{};
  std::uint64_t timestamp_ns{};
  std::uint32_t sequence{};
};

struct MarketDataEvent {
  MessageKind kind{};
  InstrumentId instrument_id{};
  Price price_ticks{};
  Quantity quantity{};
  std::uint64_t timestamp_ns{};
  FeedIssue issue{FeedIssue::None};
  std::uint32_t missing_count{};
};

struct SystemConfig {
  std::vector<InstrumentId> instruments;
  std::uint64_t seed = 1;
  std::size_t max_order_quantity = 1000;
  std::int64_t max_position = 100000;
  std::int64_t max_notional = 1000000000;
  std::int64_t max_price_deviation_pct = 20;
  bool check_duplicate_orders = true;
  std::uint64_t exchange_latency_ns = 500;
  std::size_t max_events = 0;  // 0 means unlimited
  std::size_t base_price = 10000;
  std::size_t volatility = 1;
};

struct OrderEvent {
  Action action{};
  OrderId order_id{};
  InstrumentId instrument_id{};
  Side side{};
  Price price_ticks{};
  Quantity quantity{};
  std::uint64_t timestamp_ns{};
};

struct ExecutionRecord {
  OrderId client_order_id{};
  std::int64_t exchange_order_id{};
  InstrumentId instrument_id{};
  Side side{};
  Price price_ticks{};
  Quantity quantity{};
  std::uint64_t timestamp_ns{};
  ExecutionStatus status{ExecutionStatus::Filled};
};

struct Position {
  InstrumentId instrument_id{};
  std::int64_t net_position = 0;
  Price average_entry_price = 0;
  std::int64_t realized_pnl = 0;
  std::int64_t unrealized_pnl = 0;
  std::int64_t transaction_costs = 0;
  Price mark_price = 0;
};

struct OrderRecord {
  OrderId client_order_id{};
  std::int64_t exchange_order_id{};
  InstrumentId instrument_id{};
  Side side{};
  Price price_ticks{};
  Quantity quantity{};
  Quantity remaining{};
  OrderLifecycle lifecycle{OrderLifecycle::New};
  std::uint64_t created_ns{};
  std::uint64_t updated_ns{};
};

static_assert(std::is_standard_layout_v<MarketDataMessage>,
              "MarketDataMessage must have standard layout");
static_assert(std::is_standard_layout_v<MarketDataEvent>,
              "MarketDataEvent must have standard layout");
static_assert(std::is_standard_layout_v<OrderEvent>,
              "OrderEvent must have standard layout");
static_assert(std::is_standard_layout_v<ExecutionRecord>,
              "ExecutionRecord must have standard layout");
static_assert(std::is_standard_layout_v<Position>,
              "Position must have standard layout");
static_assert(std::is_standard_layout_v<OrderRecord>,
              "OrderRecord must have standard layout");

}  // namespace hft::t2t
