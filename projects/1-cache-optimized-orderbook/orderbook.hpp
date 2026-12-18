#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

struct Order {
  int id;
  int qty;
  std::uint64_t timestamp;
};

struct Trade {
  int buy_id;
  int sell_id;
  int price_cents;
  int qty;
};

enum class Side { BUY, SELL };

class CacheOptimizedOrderBook {
  static constexpr int min_price = 10000;
  static constexpr int max_price = 20000;
  static constexpr std::size_t price_level_count =
      static_cast<std::size_t>(max_price - min_price + 1);
  static constexpr std::size_t no_order =
      std::numeric_limits<std::size_t>::max();

  struct OrderLevel {
    std::size_t head{no_order};
    std::size_t tail{no_order};
    std::size_t count{0};
    std::int64_t total_quantity{0};
  };

  struct OrderNode {
    Order order{};
    std::size_t price_index{0};
    Side side{Side::BUY};
    std::size_t previous{no_order};
    std::size_t next{no_order};
    std::size_t next_free{no_order};
  };

  std::vector<OrderLevel> bids_;
  std::vector<OrderLevel> asks_;
  std::vector<OrderNode> order_pool_;
  std::unordered_map<int, std::size_t> order_index_;
  std::vector<Trade> trade_log_;
  std::size_t free_head_;
  std::uint64_t timestamp_counter_{0};

  OrderLevel& level_for(Side side, std::size_t price_index) noexcept;
  const OrderLevel& level_for(Side side,
                              std::size_t price_index) const noexcept;
  void unlink_and_release(std::size_t node_index) noexcept;

public:
  explicit CacheOptimizedOrderBook(std::size_t order_capacity = 100000);

  // Returns false for invalid input, a duplicate ID, or an exhausted order
  // pool. Successful inserts preserve FIFO order at each price level.
  bool add_order(int id, int price_cents, int qty, Side side);

  // Returns false when id is not present.
  bool cancel_order(int id);

  // The incoming market order uses id -1 in returned Trade records.
  std::vector<Trade> match_market_order(int qty, Side side);

  int best_bid() const noexcept;
  int best_ask() const noexcept;
  std::int64_t get_bid_size_at(int price_cents) const noexcept;
  std::int64_t get_ask_size_at(int price_cents) const noexcept;

  const std::vector<Trade>& get_trades() const noexcept { return trade_log_; }
  std::size_t order_count() const noexcept { return order_index_.size(); }
  std::size_t order_capacity() const noexcept { return order_pool_.size(); }

  // Clears orders and trades while retaining the allocated pool and map
  // capacity for reuse.
  void clear() noexcept;
};
