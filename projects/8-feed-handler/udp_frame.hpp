#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace hft::feed {

enum class FrameError {
  none,
  truncated_ethernet,
  unsupported_ethertype,
  truncated_vlan,
  too_many_vlan_tags,
  truncated_ipv4,
  malformed_ipv4,
  fragmented_ipv4,
  not_udp,
  malformed_udp,
};

struct UdpPayloadResult {
  std::span<const std::byte> payload{};
  FrameError error{FrameError::none};

  [[nodiscard]] explicit operator bool() const noexcept {
    return error == FrameError::none;
  }
};

[[nodiscard]] inline std::uint16_t read_be16(std::span<const std::byte> data,
                                              std::size_t offset) noexcept {
  return static_cast<std::uint16_t>(
      (std::to_integer<std::uint8_t>(data[offset]) << 8) |
      std::to_integer<std::uint8_t>(data[offset + 1]));
}

// Returns a view into an Ethernet II frame. Supports IPv4 UDP and up to two
// 802.1Q/QinQ VLAN tags. Checksums are expected to be validated by the NIC or
// the surrounding network stack.
[[nodiscard]] inline UdpPayloadResult udp_payload(
    std::span<const std::byte> frame) noexcept {
  constexpr std::size_t ethernet_header_size = 14;
  if (frame.size() < ethernet_header_size) {
    return {.error = FrameError::truncated_ethernet};
  }

  std::uint16_t ether_type = read_be16(frame, 12);
  std::size_t network_offset = ethernet_header_size;
  unsigned vlan_tags = 0;
  while (ether_type == 0x8100 || ether_type == 0x88a8) {
    if (vlan_tags == 2) {
      return {.error = FrameError::too_many_vlan_tags};
    }
    if (frame.size() < network_offset + 4) {
      return {.error = FrameError::truncated_vlan};
    }
    ether_type = read_be16(frame, network_offset + 2);
    network_offset += 4;
    ++vlan_tags;
  }
  if (ether_type != 0x0800) {
    return {.error = FrameError::unsupported_ethertype};
  }
  if (frame.size() < network_offset + 20) {
    return {.error = FrameError::truncated_ipv4};
  }

  const auto version_and_ihl = std::to_integer<std::uint8_t>(frame[network_offset]);
  const std::size_t ip_header_size =
      static_cast<std::size_t>(version_and_ihl & 0x0fU) * 4;
  if ((version_and_ihl >> 4) != 4 || ip_header_size < 20 ||
      frame.size() < network_offset + ip_header_size) {
    return {.error = FrameError::malformed_ipv4};
  }

  const std::size_t ip_total_size = read_be16(frame, network_offset + 2);
  if (ip_total_size < ip_header_size + 8 ||
      frame.size() < network_offset + ip_total_size) {
    return {.error = FrameError::malformed_ipv4};
  }
  const auto fragment_field = read_be16(frame, network_offset + 6);
  if ((fragment_field & 0x3fffU) != 0) {
    return {.error = FrameError::fragmented_ipv4};
  }
  if (std::to_integer<std::uint8_t>(frame[network_offset + 9]) != 17) {
    return {.error = FrameError::not_udp};
  }

  const std::size_t udp_offset = network_offset + ip_header_size;
  const std::size_t udp_size = read_be16(frame, udp_offset + 4);
  if (udp_size < 8 || udp_size != ip_total_size - ip_header_size) {
    return {.error = FrameError::malformed_udp};
  }

  return {.payload = frame.subspan(udp_offset + 8, udp_size - 8)};
}

}  // namespace hft::feed
