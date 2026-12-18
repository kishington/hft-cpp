#pragma once

#include <cstdint>

namespace hft::feed {

enum class SequenceStatus {
  first,
  in_order,
  gap,
  duplicate,
  out_of_order,
};

struct SequenceObservation {
  SequenceStatus status{};
  std::uint32_t missing{};
};

class SequenceTracker {
 public:
  [[nodiscard]] SequenceObservation observe(std::uint32_t sequence) noexcept {
    if (!initialized_) {
      initialized_ = true;
      last_sequence_ = sequence;
      expected_sequence_ = sequence + 1;
      return {SequenceStatus::first, 0};
    }

    if (sequence == expected_sequence_) {
      last_sequence_ = sequence;
      expected_sequence_ = sequence + 1;
      return {SequenceStatus::in_order, 0};
    }
    if (sequence == last_sequence_) {
      return {SequenceStatus::duplicate, 0};
    }

    const std::uint32_t distance = sequence - expected_sequence_;
    if (distance < 0x80000000U) {
      last_sequence_ = sequence;
      expected_sequence_ = sequence + 1;
      return {SequenceStatus::gap, distance};
    }
    return {SequenceStatus::out_of_order, 0};
  }

 private:
  bool initialized_{false};
  std::uint32_t last_sequence_{0};
  std::uint32_t expected_sequence_{0};
};

}  // namespace hft::feed
