#pragma once

#include <cstdint>
#include <random>
#include <vector>

#include "feed_protocol.hpp"
#include "sequence_tracker.hpp"

#include "hft/tick2trade/types.hpp"

namespace hft::t2t {

inline constexpr std::uint64_t kTimestampStepNs = 1000;

inline feed::MarketDataMessage to_feed_message(const MarketDataMessage& message) {
  const feed::MessageType type =
      (message.kind == MessageKind::Quote) ? feed::MessageType::quote
                                            : feed::MessageType::trade;
  return {
      .type = type,
      .sequence = message.sequence,
      .instrument_id = message.instrument_id,
      .price_ticks = message.price_ticks,
      .quantity = static_cast<std::uint32_t>(message.quantity),
      .source_timestamp_ns = message.timestamp_ns,
  };
}

inline MarketDataMessage to_market_data_message(const feed::MarketDataMessage& message) {
  const MessageKind kind =
      (message.type == feed::MessageType::quote) ? MessageKind::Quote : MessageKind::Trade;
  return {
      .kind = kind,
      .instrument_id = message.instrument_id,
      .price_ticks = message.price_ticks,
      .quantity = message.quantity,
      .timestamp_ns = message.source_timestamp_ns,
      .sequence = message.sequence,
  };
}

class MarketDataSimulator {
 public:
  explicit MarketDataSimulator(SystemConfig config)
      : config_(config),
        rng_(config.seed ? config.seed : 1u),
        current_price_(static_cast<Price>(config.base_price)) {}

  MarketDataMessage next() {
    MarketDataMessage message;
    message.sequence = ++next_sequence_;
    message.instrument_id = pick_instrument();
    message.timestamp_ns = next_timestamp();
    message.kind = ((rng_() % 10u) == 0u) ? MessageKind::Trade : MessageKind::Quote;
    message.price_ticks = advance_price();
    if (message.kind == MessageKind::Trade) {
      const std::uint64_t max_quantity = static_cast<std::uint64_t>(config_.max_order_quantity);
      const std::uint64_t traded = 1u + (rng_() % max_quantity);
      message.quantity = static_cast<Quantity>(traded);
    } else {
      message.quantity = 0;
    }
    return message;
  }

  std::vector<MarketDataMessage> generate(std::size_t count) {
    std::vector<MarketDataMessage> messages;
    messages.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      messages.push_back(next());
    }
    return messages;
  }

 private:
  InstrumentId pick_instrument() {
    if (config_.instruments.empty()) {
      return 0;
    }
    return config_.instruments[static_cast<std::size_t>(next_instrument_++) %
                               config_.instruments.size()];
  }

  std::uint64_t next_timestamp() {
    timestamp_ += kTimestampStepNs;
    return timestamp_;
  }

  Price advance_price() {
    const std::int64_t volatility = static_cast<std::int64_t>(config_.volatility);
    const std::uint64_t span = static_cast<std::uint64_t>(2 * volatility + 1);
    const std::int64_t delta = static_cast<std::int64_t>(rng_() % span) - volatility;
    current_price_ += delta;
    if (current_price_ < 1) {
      current_price_ = 1;
    }
    return current_price_;
  }

  SystemConfig config_;
  std::mt19937_64 rng_;
  Price current_price_;
  std::uint32_t next_sequence_ = 0;
  std::uint64_t timestamp_ = 0;
  std::size_t next_instrument_ = 0;
};

inline std::vector<MarketDataEvent> classify(
    const std::vector<feed::MarketDataMessage>& messages) {
  hft::feed::SequenceTracker tracker;
  std::vector<MarketDataEvent> events;
  events.reserve(messages.size());
  for (const feed::MarketDataMessage& message : messages) {
    const hft::feed::SequenceObservation observation = tracker.observe(message.sequence);
    MarketDataEvent event;
    event.kind =
        (message.type == feed::MessageType::quote) ? MessageKind::Quote : MessageKind::Trade;
    event.instrument_id = message.instrument_id;
    event.price_ticks = message.price_ticks;
    event.quantity = message.quantity;
    event.timestamp_ns = message.source_timestamp_ns;
    switch (observation.status) {
      case hft::feed::SequenceStatus::first:
      case hft::feed::SequenceStatus::in_order:
        event.issue = FeedIssue::None;
        break;
      case hft::feed::SequenceStatus::duplicate:
        event.issue = FeedIssue::Duplicate;
        break;
      case hft::feed::SequenceStatus::gap:
        event.issue = FeedIssue::Missing;
        event.missing_count = observation.missing;
        break;
      case hft::feed::SequenceStatus::out_of_order:
        event.issue = FeedIssue::OutOfOrder;
        break;
    }
    events.push_back(event);
  }
  return events;
}

inline std::vector<MarketDataEvent> classify(
    const std::vector<MarketDataMessage>& messages) {
  std::vector<feed::MarketDataMessage> feed_messages;
  feed_messages.reserve(messages.size());
  for (const MarketDataMessage& message : messages) {
    feed_messages.push_back(to_feed_message(message));
  }
  return classify(feed_messages);
}

}  // namespace hft::t2t
