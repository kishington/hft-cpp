#include "feed_protocol.hpp"
#include "sequence_tracker.hpp"
#include "udp_receiver.hpp"

#include <array>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <string_view>

namespace {

volatile std::sig_atomic_t stop_requested = 0;

void request_stop(int) { stop_requested = 1; }

std::optional<std::uint16_t> parse_port(std::string_view text) {
  unsigned port = 0;
  const auto result =
      std::from_chars(text.data(), text.data() + text.size(), port);
  if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
      port == 0 || port > 65535) {
    return std::nullopt;
  }
  return static_cast<std::uint16_t>(port);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2 || argc > 4) {
    std::cerr << "Usage: feed_handler PORT [MULTICAST_GROUP [INTERFACE_IPV4]]\n";
    return 2;
  }

  const auto port = parse_port(argv[1]);
  if (!port.has_value()) {
    std::cerr << "PORT must be an integer in [1, 65535]\n";
    return 2;
  }

  hft::feed::UdpReceiverConfig config;
  config.port = *port;
  if (argc >= 3) {
    config.multicast_group = argv[2];
  }
  if (argc == 4) {
    config.multicast_interface = argv[3];
  }

  try {
    hft::feed::UdpReceiver receiver(config);
    std::signal(SIGINT, request_stop);
    std::signal(SIGTERM, request_stop);

    std::cout << "Listening on IPv4 UDP port " << receiver.bound_port();
    if (config.multicast_group.has_value()) {
      std::cout << ", joined multicast group " << *config.multicast_group
                << " on " << config.multicast_interface;
    }
    std::cout << "; receive buffer " << receiver.receive_buffer_bytes()
              << " bytes\n";

    std::array<std::byte, 65536> buffer{};
    hft::feed::SequenceTracker sequence_tracker;
    std::uint64_t datagrams = 0;
    std::uint64_t decoded_messages = 0;
    std::uint64_t malformed_datagrams = 0;
    std::uint64_t missing_sequences = 0;
    std::uint64_t duplicates = 0;
    std::uint64_t out_of_order = 0;
    std::uint32_t last_sequence = 0;
    auto next_report = std::chrono::steady_clock::now() +
                       std::chrono::seconds(1);

    while (stop_requested == 0) {
      const auto received = receiver.receive(buffer, std::chrono::milliseconds(100));
      if (received.has_value()) {
        ++datagrams;
        if (received->truncated) {
          ++malformed_datagrams;
        } else {
          const auto decoded = hft::feed::decode(std::span<const std::byte>(
              buffer.data(), received->copied_bytes));
          if (!decoded) {
            ++malformed_datagrams;
          } else {
            ++decoded_messages;
            last_sequence = decoded.message.sequence;
            const auto observation =
                sequence_tracker.observe(decoded.message.sequence);
            switch (observation.status) {
              case hft::feed::SequenceStatus::gap:
                missing_sequences += observation.missing;
                break;
              case hft::feed::SequenceStatus::duplicate:
                ++duplicates;
                break;
              case hft::feed::SequenceStatus::out_of_order:
                ++out_of_order;
                break;
              case hft::feed::SequenceStatus::first:
              case hft::feed::SequenceStatus::in_order:
                break;
            }
          }
        }
      }

      const auto now = std::chrono::steady_clock::now();
      if (now >= next_report) {
        std::cerr << "datagrams=" << datagrams
                  << " decoded=" << decoded_messages
                  << " malformed=" << malformed_datagrams
                  << " missing_sequences=" << missing_sequences
                  << " duplicates=" << duplicates
                  << " out_of_order=" << out_of_order
                  << " last_sequence=" << last_sequence << '\n';
        next_report = now + std::chrono::seconds(1);
      }
    }

    std::cout << "Stopped: decoded " << decoded_messages << " of " << datagrams
              << " datagrams; malformed=" << malformed_datagrams
              << ", missing_sequences=" << missing_sequences
              << ", duplicates=" << duplicates
              << ", out_of_order=" << out_of_order << '\n';
  } catch (const std::exception& error) {
    std::cerr << "feed_handler: " << error.what() << '\n';
    return 1;
  }
  return 0;
}
