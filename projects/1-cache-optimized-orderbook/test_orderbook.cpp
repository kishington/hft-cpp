#include "orderbook.hpp"
#include "hft/test_check.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using hft::test::require;

void test_validation_capacity_and_duplicate_ids() {
  CacheOptimizedOrderBook book(2);
  require(!book.add_order(-1, 10050, 1, Side::BUY),
        "negative order ID was accepted");
  require(!book.add_order(1, 10050, 0, Side::BUY),
        "zero quantity was accepted");
  require(!book.add_order(1, 9999, 1, Side::BUY),
        "out-of-range price was accepted");

  require(book.add_order(1, 10050, 10, Side::BUY), "valid bid was rejected");
  require(!book.add_order(1, 10060, 10, Side::SELL),
        "duplicate order ID was accepted");
  require(book.add_order(2, 10060, 10, Side::SELL),
        "valid ask was rejected");
  require(!book.add_order(3, 10070, 10, Side::SELL),
        "order pool accepted an item while full");
  require(book.order_count() == 2, "order count does not match pool use");
}

void test_default_capacity_uses_managed_storage() {
  CacheOptimizedOrderBook book;
  require(book.order_capacity() == 100000,
        "default order-pool capacity changed unexpectedly");
  require(book.add_order(50, 10000, 1, Side::BUY),
        "minimum supported price was rejected");
  require(book.add_order(51, 20000, 1, Side::SELL),
        "maximum supported price was rejected");
}

void test_cancel_and_best_prices() {
  CacheOptimizedOrderBook book(8);
  require(book.add_order(1, 10040, 100, Side::BUY), "first bid rejected");
  require(book.add_order(2, 10050, 50, Side::BUY), "best bid rejected");
  require(book.add_order(3, 10060, 100, Side::SELL), "best ask rejected");
  require(book.add_order(4, 10070, 50, Side::SELL), "second ask rejected");

  require(book.best_bid() == 10050, "best bid is incorrect");
  require(book.best_ask() == 10060, "best ask is incorrect");
  require(book.cancel_order(2), "existing order was not cancelled");
  require(!book.cancel_order(2), "cancel succeeded twice");
  require(book.best_bid() == 10040, "best bid did not update after cancel");
  require(book.cancel_order(3), "best ask was not cancelled");
  require(book.best_ask() == 10070, "best ask did not update after cancel");
}

void test_fifo_partial_and_full_fills() {
  CacheOptimizedOrderBook book(8);
  require(book.add_order(10, 10060, 3, Side::SELL), "first ask rejected");
  require(book.add_order(11, 10060, 4, Side::SELL), "second ask rejected");

  std::vector<Trade> first_fill;
  const auto first_fill_count = book.match_market_order(5, Side::BUY, first_fill);
  require(first_fill_count == 2, "market order did not produce two fills");
  require(first_fill[0].sell_id == 10 && first_fill[0].qty == 3,
        "same-price FIFO priority was not preserved");
  require(first_fill[1].sell_id == 11 && first_fill[1].qty == 2,
        "partial fill targeted the wrong resting order");
  require(first_fill[0].buy_id == -1 && first_fill[0].price_cents == 10060,
        "incoming market order fields are incorrect");
  require(book.get_ask_size_at(10060) == 2,
        "remaining quantity after partial fill is incorrect");
  require(book.order_count() == 1, "fully filled order remains indexed");

  std::vector<Trade> final_fill;
  const auto final_fill_count = book.match_market_order(10, Side::BUY, final_fill);
  require(final_fill_count == 1 && final_fill[0].sell_id == 11 &&
            final_fill[0].qty == 2,
        "remaining order was not fully filled");
  require(book.best_ask() == -1, "filled ask remains in the book");
  require(book.order_count() == 0, "filled order remains indexed");
  require(book.get_trades().size() == 3, "trade log did not record all fills");
}

void test_cancel_preserves_fifo_for_remaining_orders() {
  CacheOptimizedOrderBook book(4);
  require(book.add_order(60, 10070, 2, Side::SELL), "first ask rejected");
  require(book.add_order(61, 10070, 2, Side::SELL), "middle ask rejected");
  require(book.add_order(62, 10070, 3, Side::SELL), "last ask rejected");
  require(book.cancel_order(61), "middle order was not cancelled");

  std::vector<Trade> trades;
  const auto trades_count = book.match_market_order(5, Side::BUY, trades);
  require(trades_count == 2 && trades[0].sell_id == 60 &&
            trades[0].qty == 2 && trades[1].sell_id == 62 &&
            trades[1].qty == 3,
        "cancellation changed FIFO order of remaining orders");
}

void test_price_priority_and_sell_side() {
  CacheOptimizedOrderBook book(8);
  require(book.add_order(20, 10050, 2, Side::BUY), "best bid rejected");
  require(book.add_order(21, 10040, 4, Side::BUY), "lower bid rejected");

  std::vector<Trade> trades;
  const auto trades_count = book.match_market_order(5, Side::SELL, trades);
  require(trades_count == 2, "market sell did not sweep two price levels");
  require(trades[0].buy_id == 20 && trades[0].price_cents == 10050 &&
            trades[0].qty == 2,
        "market sell did not execute at the best bid first");
  require(trades[1].buy_id == 21 && trades[1].price_cents == 10040 &&
            trades[1].qty == 3,
        "market sell did not continue to the next bid");
  require(book.get_bid_size_at(10040) == 1,
        "partial bid quantity after sweep is incorrect");
  require(book.get_ask_size_at(10001) == 0,
        "empty price level has nonzero quantity");
}

void test_clear_and_reuse() {
  CacheOptimizedOrderBook book(1);
  require(book.add_order(30, 10050, 7, Side::BUY), "order rejected");
  std::vector<Trade> partial;
  require(book.match_market_order(2, Side::SELL, partial) == 1,
        "partial market execution failed");
  book.clear();

  require(book.order_count() == 0 && book.get_trades().empty(),
        "clear did not reset visible state");
  require(book.best_bid() == -1 && book.best_ask() == -1,
        "clear left a best price");
  require(book.add_order(31, 10055, 1, Side::BUY),
        "cleared pool was not reusable");
}

void test_nonpositive_market_quantity() {
  CacheOptimizedOrderBook book(2);
  require(book.add_order(40, 10060, 5, Side::SELL), "ask rejected");
  std::vector<Trade> none;
  require(book.match_market_order(0, Side::BUY, none) == 0,
        "zero-sized market order generated trades");
  require(book.match_market_order(-1, Side::BUY, none) == 0,
        "negative-sized market order generated trades");
  require(book.get_ask_size_at(10060) == 5,
        "invalid market order changed resting quantity");
}

}  // namespace

int main() {
  try {
    test_validation_capacity_and_duplicate_ids();
    test_default_capacity_uses_managed_storage();
    test_cancel_and_best_prices();
    test_fifo_partial_and_full_fills();
    test_cancel_preserves_fifo_for_remaining_orders();
    test_price_priority_and_sell_side();
    test_clear_and_reuse();
    test_nonpositive_market_quantity();
  } catch (const std::exception& error) {
    std::cerr << "Order book test failure: " << error.what() << '\n';
    return EXIT_FAILURE;
  }

  std::cout << "All order book tests passed.\n";
  return EXIT_SUCCESS;
}
