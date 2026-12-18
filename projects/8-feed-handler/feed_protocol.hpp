#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace hft::feed {

enum class MessageType : std::uint8_t {
  quote = 1,
  trade = 2,
};

struct MarketDataMessage {
  MessageType type{};
  std::uint32_t sequence{};
  std::uint32_t instrument_id{};
  std::int64_t price_ticks{};
  std::uint32_t quantity{};
  std::uint64_t source_timestamp_ns{};
};

inline constexpr std::size_t kWireMessageSize = 36;

enum class DecodeError {
  none,
  wrong_size,
  bad_magic,
  unsupported_version,
  invalid_type,
  nonzero_reserved,
};

struct DecodeResult {
  MarketDataMessage message{};
  DecodeError error{DecodeError::none};

  [[nodiscard]] explicit operator bool() const noexcept {
    return error == DecodeError::none;
  }
};

[[nodiscard]] inline std::uint32_t read_be32(std::span<const std::byte> data,
                                              std::size_t offset) noexcept {
  std::uint32_t value = 0;
  for (std::size_t i = 0; i < 4; ++i) {
    value = (value << 8) | std::to_integer<std::uint8_t>(data[offset + i]);
  }
  return value;
}

[[nodiscard]] inline std::uint64_t read_be64(std::span<const std::byte> data,
                                              std::size_t offset) noexcept {
  std::uint64_t value = 0;
  for (std::size_t i = 0; i < 8; ++i) {
    value = (value << 8) | std::to_integer<std::uint8_t>(data[offset + i]);
  }
  return value;
}

inline void write_be32(std::span<std::byte> data, std::size_t offset,
                       std::uint32_t value) noexcept {
  for (std::size_t i = 0; i < 4; ++i) {
    const auto shift = static_cast<unsigned>((3 - i) * 8);
    data[offset + i] = static_cast<std::byte>((value >> shift) & 0xffU);
  }
}

inline void write_be64(std::span<std::byte> data, std::size_t offset,
                       std::uint64_t value) noexcept {
  for (std::size_t i = 0; i < 8; ++i) {
    const auto shift = static_cast<unsigned>((7 - i) * 8);
    data[offset + i] = static_cast<std::byte>((value >> shift) & 0xffU);
  }
}

[[nodiscard]] inline DecodeResult decode(
    std::span<const std::byte> wire) noexcept {
  if (wire.size() != kWireMessageSize) {
    return {.error = DecodeError::wrong_size};
  }

  constexpr std::array<char, 4> magic{'M', 'D', 'P', '1'};
  for (std::size_t i = 0; i < magic.size(); ++i) {
    if (std::to_integer<char>(wire[i]) != magic[i]) {
      return {.error = DecodeError::bad_magic};
    }
  }
  if (std::to_integer<std::uint8_t>(wire[4]) != 1) {
    return {.error = DecodeError::unsupported_version};
  }

  const auto raw_type = std::to_integer<std::uint8_t>(wire[5]);
  if (raw_type != static_cast<std::uint8_t>(MessageType::quote) &&
      raw_type != static_cast<std::uint8_t>(MessageType::trade)) {
    return {.error = DecodeError::invalid_type};
  }
  if (wire[6] != std::byte{0} || wire[7] != std::byte{0}) {
    return {.error = DecodeError::nonzero_reserved};
  }

  return {.message = MarketDataMessage{
              .type = static_cast<MessageType>(raw_type),
              .sequence = read_be32(wire, 8),
              .instrument_id = read_be32(wire, 12),
              .price_ticks = std::bit_cast<std::int64_t>(read_be64(wire, 16)),
              .quantity = read_be32(wire, 24),
              .source_timestamp_ns = read_be64(wire, 28),
          }};
}

[[nodiscard]] inline bool encode(const MarketDataMessage& message,
                                 std::span<std::byte> wire) noexcept {
  if (wire.size() != kWireMessageSize ||
      (message.type != MessageType::quote &&
       message.type != MessageType::trade)) {
    return false;
  }

  wire[0] = static_cast<std::byte>('M');
  wire[1] = static_cast<std::byte>('D');
  wire[2] = static_cast<std::byte>('P');
  wire[3] = static_cast<std::byte>('1');
  wire[4] = std::byte{1};
  wire[5] = static_cast<std::byte>(message.type);
  wire[6] = std::byte{0};
  wire[7] = std::byte{0};
  write_be32(wire, 8, message.sequence);
  write_be32(wire, 12, message.instrument_id);
  write_be64(wire, 16, std::bit_cast<std::uint64_t>(message.price_ticks));
  write_be32(wire, 24, message.quantity);
  write_be64(wire, 28, message.source_timestamp_ns);
  return true;
}

}  // namespace hft::feed
