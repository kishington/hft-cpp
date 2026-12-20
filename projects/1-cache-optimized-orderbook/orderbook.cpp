#include "orderbook.hpp"

#include <algorithm>
#include <utility>

CacheOptimizedOrderBook::CacheOptimizedOrderBook(std::size_t order_capacity)
    : bids_(price_level_count),
      asks_(price_level_count),
      order_pool_(order_capacity),
      id_index_(order_capacity),
      free_head_(order_capacity == 0 ? no_order : 0) {
  for (std::size_t index = 0; index < order_capacity; ++index) {
    order_pool_[index].next_free =
        index + 1 < order_capacity ? index + 1 : no_order;
  }
}

CacheOptimizedOrderBook::OrderLevel& CacheOptimizedOrderBook::level_for(
    Side side, std::size_t price_index) noexcept {
  return side == Side::BUY ? bids_[price_index] : asks_[price_index];
}

const CacheOptimizedOrderBook::OrderLevel&
CacheOptimizedOrderBook::level_for(Side side,
                                   std::size_t price_index) const noexcept {
  return side == Side::BUY ? bids_[price_index] : asks_[price_index];
}

void CacheOptimizedOrderBook::unlink_and_release(
    std::size_t node_index) noexcept {
  OrderNode& node = order_pool_[node_index];
  OrderLevel& level = level_for(node.side, node.price_index);

  if (node.previous == no_order) {
    level.head = node.next;
  } else {
    order_pool_[node.previous].next = node.next;
  }
  if (node.next == no_order) {
    level.tail = node.previous;
  } else {
    order_pool_[node.next].previous = node.previous;
  }

  --level.count;
  level.total_quantity -= node.order.qty;
  node.previous = no_order;
  node.next = no_order;
  node.next_free = free_head_;
  free_head_ = node_index;
}

bool CacheOptimizedOrderBook::add_order(int id, int price_cents, int qty,
                                        Side side) {
  if (id < 0 || qty <= 0 || price_cents < min_price ||
      price_cents > max_price || free_head_ == no_order) {
    return false;
  }

  const auto price_index =
      static_cast<std::size_t>(price_cents - min_price);
  const std::size_t node_index = free_head_;
  if (!id_index_.insert(id, node_index)) {
    return false;
  }

  OrderNode& node = order_pool_[node_index];
  free_head_ = node.next_free;
  node.order = Order{id, qty, timestamp_counter_++};
  node.price_index = price_index;
  node.side = side;
  node.previous = no_order;
  node.next = no_order;
  node.next_free = no_order;

  OrderLevel& level = level_for(side, price_index);
  node.previous = level.tail;
  if (level.tail == no_order) {
    level.head = node_index;
  } else {
    order_pool_[level.tail].next = node_index;
  }
  level.tail = node_index;
  ++level.count;
  level.total_quantity += qty;
  return true;
}

bool CacheOptimizedOrderBook::cancel_order(int id) {
  std::size_t node_index = 0;
  if (!id_index_.find(id, node_index)) {
    return false;
  }
  id_index_.erase(id);
  unlink_and_release(node_index);
  return true;
}

std::size_t CacheOptimizedOrderBook::match_market_order(int qty,
                                                         Side side,
                                                         std::vector<Trade>& out) {
  const std::size_t out_start = out.size();
  if (qty <= 0) {
    return 0;
  }

  Side resting_side = side == Side::BUY ? Side::SELL : Side::BUY;
  int price_index = side == Side::BUY
                        ? 0
                        : static_cast<int>(price_level_count) - 1;
  const int direction = side == Side::BUY ? 1 : -1;

  while (qty > 0 && price_index >= 0 &&
         price_index < static_cast<int>(price_level_count)) {
    OrderLevel& level =
        level_for(resting_side, static_cast<std::size_t>(price_index));
    while (qty > 0 && level.head != no_order) {
      const std::size_t node_index = level.head;
      OrderNode& node = order_pool_[node_index];
      const int matched_qty = std::min(qty, node.order.qty);
      const int resting_order_id = node.order.id;

      if (side == Side::BUY) {
        out.push_back(
            Trade{-1, resting_order_id, price_index + min_price, matched_qty});
      } else {
        out.push_back(
            Trade{resting_order_id, -1, price_index + min_price, matched_qty});
      }

      qty -= matched_qty;
      if (matched_qty == node.order.qty) {
        id_index_.erase(resting_order_id);
        unlink_and_release(node_index);
      } else {
        node.order.qty -= matched_qty;
        level.total_quantity -= matched_qty;
      }
    }
    price_index += direction;
  }

  trade_log_.insert(trade_log_.end(),
                    out.begin() + static_cast<std::ptrdiff_t>(out_start),
                    out.end());
  return out.size() - out_start;
}

int CacheOptimizedOrderBook::best_bid() const noexcept {
  for (int index = static_cast<int>(price_level_count) - 1; index >= 0;
       --index) {
    if (bids_[static_cast<std::size_t>(index)].count != 0) {
      return index + min_price;
    }
  }
  return -1;
}

int CacheOptimizedOrderBook::best_ask() const noexcept {
  for (std::size_t index = 0; index < price_level_count; ++index) {
    if (asks_[index].count != 0) {
      return static_cast<int>(index) + min_price;
    }
  }
  return -1;
}

std::int64_t CacheOptimizedOrderBook::get_bid_size_at(
    int price_cents) const noexcept {
  if (price_cents < min_price || price_cents > max_price) {
    return 0;
  }
  const auto index = static_cast<std::size_t>(price_cents - min_price);
  return bids_[index].total_quantity;
}

std::int64_t CacheOptimizedOrderBook::get_ask_size_at(
    int price_cents) const noexcept {
  if (price_cents < min_price || price_cents > max_price) {
    return 0;
  }
  const auto index = static_cast<std::size_t>(price_cents - min_price);
  return asks_[index].total_quantity;
}

void CacheOptimizedOrderBook::clear() noexcept {
  std::fill(bids_.begin(), bids_.end(), OrderLevel{});
  std::fill(asks_.begin(), asks_.end(), OrderLevel{});
  id_index_.reset();
  trade_log_.clear();

  free_head_ = order_pool_.empty() ? no_order : 0;
  for (std::size_t index = 0; index < order_pool_.size(); ++index) {
    order_pool_[index].next_free =
        index + 1 < order_pool_.size() ? index + 1 : no_order;
    order_pool_[index].previous = no_order;
    order_pool_[index].next = no_order;
  }
  timestamp_counter_ = 0;
}
