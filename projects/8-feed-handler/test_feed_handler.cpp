#include "feed_protocol.hpp"
#include "sequence_tracker.hpp"
#include "udp_frame.hpp"
#include "udp_receiver.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

void require(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

template <typename Function>
void require_throws(Function&& function, const char* message) {
  bool threw = false;
  try {
    function();
  } catch (const std::exception&) {
    threw = true;
  }
  require(threw, message);
}

class SocketGuard {
 public:
  explicit SocketGuard(int descriptor) : descriptor_(descriptor) {}
  ~SocketGuard() {
    if (descriptor_ >= 0) {
      ::close(descriptor_);
    }
  }
  SocketGuard(const SocketGuard&) = delete;
  SocketGuard& operator=(const SocketGuard&) = delete;
  [[nodiscard]] int get() const noexcept { return descriptor_; }

 private:
  int descriptor_;
};

void write_be16(std::span<std::byte> bytes, std::size_t offset,
                std::uint16_t value) {
  bytes[offset] = static_cast<std::byte>((value >> 8) & 0xffU);
  bytes[offset + 1] = static_cast<std::byte>(value & 0xffU);
}

std::vector<std::byte> make_udp_frame(
    std::span<const std::byte> payload, bool vlan = false) {
  const std::size_t ethernet_size = vlan ? 18 : 14;
  const std::size_t frame_size = ethernet_size + 20 + 8 + payload.size();
  std::vector<std::byte> frame(frame_size);
  if (vlan) {
    write_be16(frame, 12, 0x8100);
    write_be16(frame, 14, 7);
    write_be16(frame, 16, 0x0800);
  } else {
    write_be16(frame, 12, 0x0800);
  }

  const auto ip = ethernet_size;
  frame[ip] = std::byte{0x45};
  write_be16(frame, ip + 2,
             static_cast<std::uint16_t>(20 + 8 + payload.size()));
  frame[ip + 8] = std::byte{64};
  frame[ip + 9] = std::byte{17};

  const auto udp = ip + 20;
  write_be16(frame, udp, 10000);
  write_be16(frame, udp + 2, 20000);
  write_be16(frame, udp + 4,
             static_cast<std::uint16_t>(8 + payload.size()));
  std::memcpy(frame.data() + udp + 8, payload.data(), payload.size());
  return frame;
}

void test_protocol_round_trip_and_validation() {
  const hft::feed::MarketDataMessage expected{
      .type = hft::feed::MessageType::trade,
      .sequence = 0x01020304,
      .instrument_id = 0xa0b0c0d0,
      .price_ticks = -9876543210,
      .quantity = 900,
      .source_timestamp_ns = 1234567890123,
  };
  std::array<std::byte, hft::feed::kWireMessageSize> wire{};
  require(hft::feed::encode(expected, wire), "valid message should encode");
  const auto decoded = hft::feed::decode(wire);
  require(static_cast<bool>(decoded), "valid message should decode");
  require(decoded.message.type == expected.type, "message type round trip");
  require(decoded.message.sequence == expected.sequence, "sequence round trip");
  require(decoded.message.instrument_id == expected.instrument_id,
          "instrument round trip");
  require(decoded.message.price_ticks == expected.price_ticks,
          "signed price round trip");
  require(decoded.message.quantity == expected.quantity, "quantity round trip");
  require(decoded.message.source_timestamp_ns == expected.source_timestamp_ns,
          "timestamp round trip");

  require(!hft::feed::encode(expected,
                             std::span<std::byte>(wire.data(), wire.size() - 1)),
          "encode must reject the wrong output size");
  auto invalid_type = expected;
  invalid_type.type = static_cast<hft::feed::MessageType>(99);
  require(!hft::feed::encode(invalid_type, wire),
          "encode must reject an unknown message type");

  require(hft::feed::decode(std::span<const std::byte>(wire.data(), wire.size() - 1))
              .error == hft::feed::DecodeError::wrong_size,
          "decode must reject a short message");
  auto oversized = std::array<std::byte, hft::feed::kWireMessageSize + 1>{};
  require(hft::feed::decode(oversized).error == hft::feed::DecodeError::wrong_size,
          "decode must reject an oversized message");

  const auto expect_error = [&](std::size_t offset, std::byte value,
                                hft::feed::DecodeError expected_error,
                                const char* message) {
    auto malformed = wire;
    malformed[offset] = value;
    require(hft::feed::decode(malformed).error == expected_error, message);
  };
  expect_error(0, std::byte{'X'}, hft::feed::DecodeError::bad_magic,
               "decode must reject bad magic");
  expect_error(4, std::byte{2}, hft::feed::DecodeError::unsupported_version,
               "decode must reject unknown versions");
  expect_error(5, std::byte{99}, hft::feed::DecodeError::invalid_type,
               "decode must reject unknown message types");
  expect_error(6, std::byte{1}, hft::feed::DecodeError::nonzero_reserved,
               "decode must reject nonzero reserved bytes");
}

void test_sequence_tracking() {
  hft::feed::SequenceTracker tracker;
  require(tracker.observe(10).status == hft::feed::SequenceStatus::first,
          "first sequence should initialize tracker");
  require(tracker.observe(11).status == hft::feed::SequenceStatus::in_order,
          "next sequence should be in order");
  const auto gap = tracker.observe(14);
  require(gap.status == hft::feed::SequenceStatus::gap && gap.missing == 2,
          "forward jump should report missing messages");
  require(tracker.observe(14).status == hft::feed::SequenceStatus::duplicate,
          "repeated last sequence should be a duplicate");
  require(tracker.observe(13).status == hft::feed::SequenceStatus::out_of_order,
          "older sequence should be out of order");

  hft::feed::SequenceTracker wrap_tracker;
  require(wrap_tracker.observe(UINT32_MAX).status ==
              hft::feed::SequenceStatus::first,
          "wrap tracker should initialize at maximum sequence");
  require(wrap_tracker.observe(0).status == hft::feed::SequenceStatus::in_order,
          "sequence comparison should handle uint32 wraparound");
}

void test_ethernet_ipv4_udp_parser() {
  std::array<std::byte, hft::feed::kWireMessageSize> payload{};
  const auto frame = make_udp_frame(payload);
  const auto parsed = hft::feed::udp_payload(frame);
  require(static_cast<bool>(parsed), "valid UDP frame should parse");
  require(parsed.payload.size() == payload.size(), "payload size should match");
  require(parsed.payload.data() == frame.data() + 42,
          "parser should return a non-owning payload view");

  const auto vlan_frame = make_udp_frame(payload, true);
  const auto vlan_parsed = hft::feed::udp_payload(vlan_frame);
  require(static_cast<bool>(vlan_parsed), "single-tag VLAN frame should parse");
  require(vlan_parsed.payload.data() == vlan_frame.data() + 46,
          "VLAN payload offset should be correct");

  require(hft::feed::udp_payload(std::span<const std::byte>(frame.data(), 10))
              .error == hft::feed::FrameError::truncated_ethernet,
          "parser should reject a short Ethernet header");
  auto fragmented = frame;
  write_be16(fragmented, 14 + 6, 0x2000);
  require(hft::feed::udp_payload(fragmented).error ==
              hft::feed::FrameError::fragmented_ipv4,
          "parser should reject fragmented IPv4 packets");
  auto non_udp = frame;
  non_udp[14 + 9] = std::byte{6};
  require(hft::feed::udp_payload(non_udp).error == hft::feed::FrameError::not_udp,
          "parser should reject non-UDP IPv4 packets");
  auto bad_udp_length = frame;
  write_be16(bad_udp_length, 14 + 20 + 4, 7);
  require(hft::feed::udp_payload(bad_udp_length).error ==
              hft::feed::FrameError::malformed_udp,
          "parser should reject invalid UDP lengths");
}

void test_udp_receiver_loopback_and_failures() {
  hft::feed::UdpReceiver receiver(
      hft::feed::UdpReceiverConfig{.bind_address = "127.0.0.1", .port = 0});
  require(receiver.bound_port() != 0, "ephemeral bind should expose assigned port");

  std::array<std::byte, 64> receive_buffer{};
  require(!receiver.receive(receive_buffer, std::chrono::milliseconds(1)).has_value(),
          "receive should time out when no datagram is queued");
  require_throws(
      [&] { (void)receiver.receive(std::span<std::byte>{},
                                   std::chrono::milliseconds(1)); },
      "receive should reject an empty buffer");
  require_throws(
      [&] { (void)receiver.receive(receive_buffer,
                                   std::chrono::milliseconds(-1)); },
      "receive should reject a negative timeout");

  SocketGuard sender(::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
  require(sender.get() >= 0, "sender socket should be created");
  sockaddr_in destination{};
  destination.sin_family = AF_INET;
  destination.sin_port = htons(receiver.bound_port());
  require(::inet_pton(AF_INET, "127.0.0.1", &destination.sin_addr) == 1,
          "loopback address should parse");

  std::array<std::byte, hft::feed::kWireMessageSize> wire{};
  const hft::feed::MarketDataMessage expected{
      .type = hft::feed::MessageType::quote,
      .sequence = 42,
      .instrument_id = 7,
      .price_ticks = 10125,
      .quantity = 50,
      .source_timestamp_ns = 99,
  };
  require(hft::feed::encode(expected, wire), "loopback message should encode");
  const auto sent = ::sendto(sender.get(), wire.data(), wire.size(), 0,
                             reinterpret_cast<const sockaddr*>(&destination),
                             sizeof(destination));
  require(sent == static_cast<ssize_t>(wire.size()),
          "loopback datagram should send completely");

  const auto received = receiver.receive(receive_buffer, std::chrono::seconds(1));
  require(received.has_value() && !received->truncated,
          "loopback datagram should be received without truncation");
  const auto decoded = hft::feed::decode(std::span<const std::byte>(
      receive_buffer.data(), received->copied_bytes));
  require(decoded && decoded.message.sequence == expected.sequence,
          "received datagram should parse as the sent update");

  std::array<std::byte, 128> large_datagram{};
  const auto large_sent = ::sendto(
      sender.get(), large_datagram.data(), large_datagram.size(), 0,
      reinterpret_cast<const sockaddr*>(&destination), sizeof(destination));
  require(large_sent == static_cast<ssize_t>(large_datagram.size()),
          "large test datagram should send");
  std::array<std::byte, 8> short_buffer{};
  const auto truncated =
      receiver.receive(short_buffer, std::chrono::seconds(1));
  require(truncated.has_value() && truncated->truncated &&
              truncated->copied_bytes == short_buffer.size(),
          "receiver should report datagram truncation");

  require_throws(
      [] { hft::feed::UdpReceiver invalid({.bind_address = "not-an-ip"}); },
      "receiver should reject malformed bind addresses");
  require_throws(
      [] { hft::feed::UdpReceiver invalid({.receive_buffer_bytes = -1}); },
      "receiver should reject a negative receive-buffer request");
}

}  // namespace

int main() {
  try {
    test_protocol_round_trip_and_validation();
    test_sequence_tracking();
    test_ethernet_ipv4_udp_parser();
    test_udp_receiver_loopback_and_failures();
    std::cout << "All feed-handler tests passed\n";
  } catch (const std::exception& error) {
    std::cerr << "Feed-handler test failure: " << error.what() << '\n';
    return 1;
  }
}
