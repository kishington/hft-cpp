#include "test_check.hpp"
#include "market_data.hpp"

int main() {
  using hft::t2t::MarketDataSimulator;
  using hft::t2t::SystemConfig;
  using hft::t2t::MarketDataMessage;
  using hft::t2t::classify;
  using hft::t2t::FeedIssue;

  SystemConfig config;
  config.seed = 42;
  config.base_price = 10000;
  config.volatility = 1;
  config.instruments = {1, 2, 3};
  config.max_order_quantity = 1000;

  MarketDataSimulator sim(config);
  MarketDataMessage first = sim.next();
  CHECK(first.sequence == 1);
  CHECK(first.instrument_id == 1);
  CHECK(first.timestamp_ns == 1000);
  CHECK(first.price_ticks >= 9999 && first.price_ticks <= 10001);
  CHECK(first.kind == hft::t2t::MessageKind::Quote ||
        first.kind == hft::t2t::MessageKind::Trade);
  if (first.kind == hft::t2t::MessageKind::Quote) {
    CHECK(first.quantity == 0);
  } else {
    CHECK(first.quantity >= 1);
  }

  for (std::uint32_t i = 1; i < 50; ++i) {
    MarketDataMessage message = sim.next();
    CHECK(message.sequence == i + 1);
    CHECK(message.timestamp_ns == 1000ULL * (i + 1));
    CHECK(message.instrument_id == 1 || message.instrument_id == 2 ||
          message.instrument_id == 3);
    if (message.kind == hft::t2t::MessageKind::Quote) {
      CHECK(message.quantity == 0);
    } else {
      CHECK(message.quantity >= 1);
    }
  }

  MarketDataSimulator sim_a(config);
  MarketDataSimulator sim_b(config);
  const auto messages_a = sim_a.generate(25);
  const auto messages_b = sim_b.generate(25);
  CHECK(messages_a.size() == 25);
  for (std::size_t i = 0; i < 25; ++i) {
    CHECK(messages_a[i].sequence == messages_b[i].sequence);
    CHECK(messages_a[i].kind == messages_b[i].kind);
    CHECK(messages_a[i].instrument_id == messages_b[i].instrument_id);
    CHECK(messages_a[i].price_ticks == messages_b[i].price_ticks);
    CHECK(messages_a[i].quantity == messages_b[i].quantity);
    CHECK(messages_a[i].timestamp_ns == messages_b[i].timestamp_ns);
  }

  MarketDataMessage system_message;
  system_message.kind = hft::t2t::MessageKind::Quote;
  system_message.instrument_id = 7;
  system_message.price_ticks = 1234;
  system_message.quantity = 0;
  system_message.timestamp_ns = 99;
  system_message.sequence = 5;
  const auto feed_message = hft::t2t::to_feed_message(system_message);
  CHECK(feed_message.type == hft::feed::MessageType::quote);
  CHECK(feed_message.sequence == 5);
  CHECK(feed_message.instrument_id == 7);
  CHECK(feed_message.price_ticks == 1234);
  CHECK(feed_message.quantity == 0);
  CHECK(feed_message.source_timestamp_ns == 99);
  const auto restored = hft::t2t::to_market_data_message(feed_message);
  CHECK(restored.kind == hft::t2t::MessageKind::Quote);
  CHECK(restored.instrument_id == 7);
  CHECK(restored.price_ticks == 1234);
  CHECK(restored.quantity == 0);
  CHECK(restored.timestamp_ns == 99);
  CHECK(restored.sequence == 5);

  std::vector<MarketDataMessage> replay;
  replay.push_back(system_message);
  replay.push_back(system_message);
  replay.push_back(system_message);
  replay[2].sequence = 8;
  const auto events = classify(replay);
  CHECK(events.size() == 3);
  CHECK(events[0].issue == FeedIssue::None);
  CHECK(events[1].issue == FeedIssue::Duplicate);
  CHECK(events[2].issue == FeedIssue::Missing);
  CHECK(events[2].missing_count == 2);

  std::vector<hft::feed::MarketDataMessage> wire_messages = {
      {hft::feed::MessageType::quote, 1, 1, 100, 0, 1},
      {hft::feed::MessageType::quote, 2, 1, 101, 0, 2},
      {hft::feed::MessageType::quote, 2, 1, 102, 0, 3},
      {hft::feed::MessageType::quote, 4, 1, 103, 0, 4},
      {hft::feed::MessageType::quote, 3, 1, 104, 0, 5},
  };
  const auto wire_events = classify(wire_messages);
  CHECK(wire_events.size() == 5);
  CHECK(wire_events[0].issue == FeedIssue::None);
  CHECK(wire_events[1].issue == FeedIssue::None);
  CHECK(wire_events[2].issue == FeedIssue::Duplicate);
  CHECK(wire_events[3].issue == FeedIssue::Missing);
  CHECK(wire_events[3].missing_count == 1);
  CHECK(wire_events[4].issue == FeedIssue::OutOfOrder);

  CHECK(tick2trade_test_failures == 0);
  return tick2trade_test_failures == 0 ? 0 : 1;
}
