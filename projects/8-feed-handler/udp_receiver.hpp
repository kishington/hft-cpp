#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace hft::feed {

struct UdpReceiverConfig {
  std::string bind_address{"0.0.0.0"};
  std::uint16_t port{0};
  std::optional<std::string> multicast_group{};
  std::string multicast_interface{"0.0.0.0"};
  int receive_buffer_bytes{0};
};

struct DatagramInfo {
  std::size_t copied_bytes{};
  bool truncated{false};
};

class UdpReceiver {
 public:
  explicit UdpReceiver(const UdpReceiverConfig& config);
  ~UdpReceiver();

  UdpReceiver(const UdpReceiver&) = delete;
  UdpReceiver& operator=(const UdpReceiver&) = delete;
  UdpReceiver(UdpReceiver&& other) noexcept;
  UdpReceiver& operator=(UdpReceiver&& other) noexcept;

  [[nodiscard]] std::optional<DatagramInfo> receive(
      std::span<std::byte> buffer, std::chrono::milliseconds timeout);
  [[nodiscard]] std::uint16_t bound_port() const noexcept { return port_; }
  [[nodiscard]] int receive_buffer_bytes() const noexcept {
    return receive_buffer_bytes_;
  }

 private:
  void close() noexcept;

  int socket_{-1};
  std::uint16_t port_{0};
  int receive_buffer_bytes_{0};
};

}  // namespace hft::feed
