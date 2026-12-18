#pragma once

#include <array>
#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

// A bounded queue. Power-of-two capacities use mask indexing; other positive
// capacities use modulo indexing. Use either the SPSC API or the MPMC API for
// the lifetime of an instance; mixing modes or calling reset concurrently is
// unsupported.
template <typename T, std::size_t SIZE = 4096>
class BoundedRingBuffer {
  static_assert(SIZE > 0, "SIZE must be positive");
  static_assert(SIZE <= std::numeric_limits<std::uint64_t>::max() / 2,
                "SIZE must be less than half the sequence counter range");

  static constexpr std::uint64_t capacity =
      static_cast<std::uint64_t>(SIZE);
  static constexpr bool power_of_two = (SIZE & (SIZE - 1)) == 0;
  static constexpr std::uint64_t mask = capacity - 1;
  static constexpr std::uint64_t half_counter_range =
      std::numeric_limits<std::uint64_t>::max() / 2;

  static constexpr std::size_t slot_index(
      std::uint64_t position) noexcept {
    if constexpr (power_of_two) {
      return static_cast<std::size_t>(position & mask);
    }
    return static_cast<std::size_t>(position % capacity);
  }

  struct Slot {
    std::atomic<std::uint64_t> sequence{0};
    std::optional<T> value;
  };

  std::array<Slot, SIZE> buffer_{};
  alignas(64) std::atomic<std::uint64_t> enqueue_position_{0};
  alignas(64) std::atomic<std::uint64_t> dequeue_position_{0};

  template <typename U>
  bool push_spsc_impl(U&& value) {
    const auto position = enqueue_position_.load(std::memory_order_relaxed);
    Slot& slot = buffer_[slot_index(position)];
    if (slot.sequence.load(std::memory_order_acquire) != position) {
      return false;
    }

    slot.value.emplace(std::forward<U>(value));
    slot.sequence.store(position + 1, std::memory_order_release);
    enqueue_position_.store(position + 1, std::memory_order_relaxed);
    return true;
  }

  template <typename U>
  bool push_mpmc_impl(U&& value) {
    std::uint64_t position =
        enqueue_position_.load(std::memory_order_relaxed);
    Slot* slot = nullptr;

    for (;;) {
      slot = &buffer_[slot_index(position)];
      const auto sequence = slot->sequence.load(std::memory_order_acquire);
      const auto difference = sequence - position;

      if (difference == 0) {
        if (enqueue_position_.compare_exchange_weak(
                position, position + 1, std::memory_order_relaxed,
                std::memory_order_relaxed)) {
          break;
        }
      } else if (difference > half_counter_range) {
        return false;
      } else {
        position = enqueue_position_.load(std::memory_order_relaxed);
      }
    }

    slot->value.emplace(std::forward<U>(value));
    slot->sequence.store(position + 1, std::memory_order_release);
    return true;
  }

public:
  static constexpr std::size_t capacity_value = SIZE;
  static constexpr bool atomics_are_always_lock_free =
      std::atomic<std::uint64_t>::is_always_lock_free;

  BoundedRingBuffer() {
    for (std::uint64_t index = 0; index < capacity; ++index) {
      buffer_[index].sequence.store(index, std::memory_order_relaxed);
    }
  }

  BoundedRingBuffer(const BoundedRingBuffer&) = delete;
  BoundedRingBuffer& operator=(const BoundedRingBuffer&) = delete;
  BoundedRingBuffer(BoundedRingBuffer&&) = delete;
  BoundedRingBuffer& operator=(BoundedRingBuffer&&) = delete;

  // One producer and one consumer only. On success the payload is published
  // before the release store to the slot sequence.
  template <typename U>
    requires std::is_nothrow_constructible_v<T, U&&>
  bool push_spsc(U&& value) {
    return push_spsc_impl(std::forward<U>(value));
  }

  // One producer and one consumer only. T must be nothrow move-assignable so
  // the slot cannot be left half-consumed if moving the payload throws.
  bool pop_spsc(T& value) noexcept
    requires std::is_nothrow_move_assignable_v<T>
  {
    const auto position = dequeue_position_.load(std::memory_order_relaxed);
    Slot& slot = buffer_[slot_index(position)];
    if (slot.sequence.load(std::memory_order_acquire) != position + 1) {
      return false;
    }

    value = std::move(*slot.value);
    slot.value.reset();
    slot.sequence.store(position + capacity, std::memory_order_release);
    dequeue_position_.store(position + 1, std::memory_order_relaxed);
    return true;
  }

  // Bounded MPMC operation using a per-slot sequence number. CAS reservation
  // is not wait-free, and a preempted reservation can block FIFO consumers.
  // Use nothrow payload construction so a reserved position cannot be
  // abandoned by an exception.
  template <typename U>
    requires std::is_nothrow_constructible_v<T, U&&>
  bool push_mpmc(U&& value) {
    return push_mpmc_impl(std::forward<U>(value));
  }

  bool pop_mpmc(T& value) noexcept
    requires std::is_nothrow_move_assignable_v<T>
  {
    std::uint64_t position =
        dequeue_position_.load(std::memory_order_relaxed);
    Slot* slot = nullptr;

    for (;;) {
      slot = &buffer_[slot_index(position)];
      const auto sequence = slot->sequence.load(std::memory_order_acquire);
      const auto expected_sequence = position + 1;
      const auto difference = sequence - expected_sequence;

      if (difference == 0) {
        if (dequeue_position_.compare_exchange_weak(
                position, position + 1, std::memory_order_relaxed,
                std::memory_order_relaxed)) {
          break;
        }
      } else if (difference > half_counter_range) {
        return false;
      } else {
        position = dequeue_position_.load(std::memory_order_relaxed);
      }
    }

    value = std::move(*slot->value);
    slot->value.reset();
    slot->sequence.store(position + capacity, std::memory_order_release);
    return true;
  }

  // A snapshot that may include operations reserved but not yet published.
  std::size_t approximate_size() const noexcept {
    const auto enqueued = enqueue_position_.load(std::memory_order_acquire);
    const auto dequeued = dequeue_position_.load(std::memory_order_acquire);
    const auto distance = enqueued - dequeued;
    return static_cast<std::size_t>(
        distance > capacity ? capacity : distance);
  }

  // Call only when no producer or consumer is accessing this instance.
  void reset() noexcept
    requires std::is_nothrow_destructible_v<T>
  {
    for (std::uint64_t index = 0; index < capacity; ++index) {
      buffer_[index].value.reset();
      buffer_[index].sequence.store(index, std::memory_order_relaxed);
    }
    enqueue_position_.store(0, std::memory_order_relaxed);
    dequeue_position_.store(0, std::memory_order_relaxed);
  }
};

// Source compatibility for the original project type name. The SPSC path is
// algorithmically wait-free; the MPMC path does not promise wait-free progress.
template <typename T, std::size_t SIZE = 4096>
using WaitFreeRingBuffer = BoundedRingBuffer<T, SIZE>;
