#pragma once

#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <limits>
#include <utility>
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

class BoundedIdIndex {
 public:
  explicit BoundedIdIndex(std::size_t capacity)
      : mask_(next_power_of_two(capacity) - 1),
        slots_(mask_ + 1),
        state_(mask_ + 1, kEmpty) {}

  bool find(int id, std::size_t& node_index) const {
    std::size_t slot = id_hash(id) & mask_;
    for (std::size_t probe = 0; probe <= mask_; ++probe) {
      if (state_[slot] == kEmpty) {
        return false;
      }
      if (state_[slot] == kUsed && slots_[slot].first == id) {
        node_index = slots_[slot].second;
        return true;
      }
      slot = (slot + 1) & mask_;
    }
    return false;
  }

  bool insert(int id, std::size_t node_index) {
    std::size_t slot = id_hash(id) & mask_;
    for (std::size_t probe = 0; probe <= mask_; ++probe) {
      if (state_[slot] == kEmpty) {
        state_[slot] = kUsed;
        slots_[slot] = {id, node_index};
        ++size_;
        return true;
      }
      if (state_[slot] == kUsed && slots_[slot].first == id) {
        return false;
      }
      slot = (slot + 1) & mask_;
    }
    return false;
  }

  void erase(int id) {
    std::size_t slot = id_hash(id) & mask_;
    for (std::size_t probe = 0; probe <= mask_; ++probe) {
      if (state_[slot] == kEmpty) {
        return;
      }
      if (state_[slot] == kUsed && slots_[slot].first == id) {
        state_[slot] = kDeleted;
        --size_;
        return;
      }
      slot = (slot + 1) & mask_;
    }
  }

  std::size_t size() const { return size_; }

  void reset() {
    std::fill(state_.begin(), state_.end(), kEmpty);
    size_ = 0;
  }

 private:
  static constexpr std::uint8_t kEmpty = 0;
  static constexpr std::uint8_t kUsed = 1;
  static constexpr std::uint8_t kDeleted = 2;

  static std::size_t next_power_of_two(std::size_t value) {
    std::size_t power = 1;
    while (power < value) {
      power <<= 1;
    }
    return power;
  }

  static std::size_t id_hash(int id) noexcept {
    std::size_t hash = static_cast<std::size_t>(
        static_cast<std::uint32_t>(id));
    hash ^= hash >> 16;
    return hash;
  }

  std::size_t mask_;
  std::vector<std::pair<int, std::size_t>> slots_;
  std::vector<std::uint8_t> state_;
  std::size_t size_{0};
};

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
  BoundedIdIndex id_index_;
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
  // Trades are appended to `out`; returns the number of trades appended.
  std::size_t match_market_order(int qty, Side side,
                                 std::vector<Trade>& out);

  int best_bid() const noexcept;
  int best_ask() const noexcept;
  std::int64_t get_bid_size_at(int price_cents) const noexcept;
  std::int64_t get_ask_size_at(int price_cents) const noexcept;

  const std::vector<Trade>& get_trades() const noexcept { return trade_log_; }
  std::size_t order_count() const noexcept { return id_index_.size(); }
  std::size_t order_capacity() const noexcept { return order_pool_.size(); }

  // Clears orders and trades while retaining the allocated pool and map
  // capacity for reuse.
  void clear() noexcept;
};
