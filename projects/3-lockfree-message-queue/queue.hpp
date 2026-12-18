#pragma once

#include "ringbuffer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

template <std::size_t MESSAGE_SIZE = 256, std::size_t POOL_SIZE = 100000>
class BoundedMessageQueue {
  static_assert(MESSAGE_SIZE > 0, "MESSAGE_SIZE must be positive");
  static_assert(POOL_SIZE > 0, "POOL_SIZE must be positive");
  static_assert(POOL_SIZE <= std::numeric_limits<std::uint64_t>::max() / 2,
                "POOL_SIZE must be less than half the sequence counter range");

  struct Message {
    std::array<std::uint8_t, MESSAGE_SIZE> payload;
    std::size_t length;
    std::int64_t timestamp_ns;
  };

  using Ring = BoundedRingBuffer<Message, POOL_SIZE>;
  std::unique_ptr<Ring> ring_;

public:
  static constexpr std::size_t message_capacity = MESSAGE_SIZE;
  static constexpr std::size_t queue_capacity = POOL_SIZE;

  BoundedMessageQueue() : ring_(std::make_unique<Ring>()) {}

  BoundedMessageQueue(const BoundedMessageQueue&) = delete;
  BoundedMessageQueue& operator=(const BoundedMessageQueue&) = delete;
  BoundedMessageQueue(BoundedMessageQueue&&) = delete;
  BoundedMessageQueue& operator=(BoundedMessageQueue&&) = delete;

  bool enqueue(const std::uint8_t* message, std::size_t length,
               std::int64_t timestamp_ns) noexcept {
    if (length > MESSAGE_SIZE || (length != 0 && message == nullptr)) {
      return false;
    }

    Message value;
    value.length = length;
    value.timestamp_ns = timestamp_ns;
    if (length != 0) {
      std::memcpy(value.payload.data(), message, length);
    }
    return ring_->push_mpmc(std::move(value));
  }

  // The legacy overload assumes the destination has MESSAGE_SIZE bytes.
  bool dequeue(std::uint8_t* message, std::size_t& length,
               std::int64_t& timestamp_ns) noexcept {
    return dequeue(message, MESSAGE_SIZE, length, timestamp_ns);
  }

  // Validate the destination before consuming, so a short buffer never loses
  // a queued message. The destination must have room for MESSAGE_SIZE bytes.
  bool dequeue(std::uint8_t* message, std::size_t output_capacity,
               std::size_t& length, std::int64_t& timestamp_ns) noexcept {
    if (output_capacity < MESSAGE_SIZE || message == nullptr) {
      return false;
    }

    Message value;
    if (!ring_->pop_mpmc(value)) {
      return false;
    }

    if (value.length != 0) {
      std::memcpy(message, value.payload.data(), value.length);
    }
    length = value.length;
    timestamp_ns = value.timestamp_ns;
    return true;
  }

  std::size_t approximate_size() const noexcept {
    return ring_->approximate_size();
  }
};

// Source compatibility for the original type name. The implementation uses a
// CAS-based MPMC ring and makes no formal lock-free progress guarantee when a
// thread is suspended after reserving a position.
template <std::size_t MESSAGE_SIZE = 256, std::size_t POOL_SIZE = 100000>
using LockFreeMessageQueue = BoundedMessageQueue<MESSAGE_SIZE, POOL_SIZE>;
