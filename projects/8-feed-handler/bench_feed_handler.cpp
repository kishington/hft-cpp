#include "feed_protocol.hpp"
#include "sequence_tracker.hpp"
#include "udp_receiver.hpp"

#include "../common/benchmark_affinity.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <latch>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using Clock = std::chrono::steady_clock;

std::uint64_t now_ns() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          Clock::now().time_since_epoch())
          .count());
}

std::optional<std::uint64_t> percentile(const std::vector<std::uint64_t>& values,
                                        double percentile_value) {
  if (values.empty()) {
    return std::nullopt;
  }
  const auto rank = static_cast<std::size_t>(
      std::ceil(percentile_value * static_cast<double>(values.size())));
  return values[std::max<std::size_t>(rank, 1) - 1];
}

std::optional<std::uint64_t> parse_count(std::string_view input) {
  std::uint64_t count = 0;
  const auto result =
      std::from_chars(input.data(), input.data() + input.size(), count);
  if (result.ec != std::errc{} || result.ptr != input.data() + input.size() ||
      count == 0 || count > 10'000'000) {
    return std::nullopt;
  }
  return count;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 2) {
    std::cerr << "Usage: bench_feed_handler [MESSAGE_COUNT]\n";
    return 2;
  }
  const auto message_count =
      argc == 2 ? parse_count(argv[1]) : std::optional<std::uint64_t>{100'000};
  if (!message_count.has_value()) {
    std::cerr << "MESSAGE_COUNT must be an integer in [1, 10000000]\n";
    return 2;
  }

  try {
    const auto cpus = hft_bench::requested_cpus(2);
    const int receiver_affinity_error = hft_bench::pin_current_thread(cpus, 1);

    hft::feed::UdpReceiver receiver(hft::feed::UdpReceiverConfig{
        .bind_address = "127.0.0.1",
        .port = 0,
        .receive_buffer_bytes = 4 * 1024 * 1024,
    });
    const int sender_socket = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sender_socket < 0) {
      throw std::system_error(errno, std::system_category(), "socket");
    }

    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_port = htons(receiver.bound_port());
    if (::inet_pton(AF_INET, "127.0.0.1", &destination.sin_addr) != 1) {
      ::close(sender_socket);
      throw std::runtime_error("could not configure loopback destination");
    }

    std::latch sender_ready(1);
    std::atomic<bool> start{false};
    std::atomic<bool> sender_done{false};
    std::atomic<std::uint64_t> sent{0};
    std::atomic<std::uint64_t> send_errors{0};
    std::atomic<int> sender_affinity_error{0};
    Clock::time_point sender_finished{};
    std::thread sender([&] {
      sender_affinity_error.store(hft_bench::pin_current_thread(cpus, 0),
                                  std::memory_order_relaxed);
      sender_ready.count_down();
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }

      std::array<std::byte, hft::feed::kWireMessageSize> wire{};
      std::uint64_t sent_count = 0;
      std::uint64_t send_error_count = 0;
      for (std::uint64_t sequence = 0; sequence < *message_count; ++sequence) {
        const hft::feed::MarketDataMessage update{
            .type = hft::feed::MessageType::trade,
            .sequence = static_cast<std::uint32_t>(sequence),
            .instrument_id = 1,
            .price_ticks = 100'000 + static_cast<std::int64_t>(sequence % 100),
            .quantity = 10,
            .source_timestamp_ns = now_ns(),
        };
        if (!hft::feed::encode(update, wire)) {
          ++send_error_count;
          continue;
        }
        const auto result = ::sendto(
            sender_socket, wire.data(), wire.size(), 0,
            reinterpret_cast<const sockaddr*>(&destination), sizeof(destination));
        if (result == static_cast<ssize_t>(wire.size())) {
          ++sent_count;
        } else {
          ++send_error_count;
        }
      }
      sender_finished = Clock::now();
      sent.store(sent_count, std::memory_order_relaxed);
      send_errors.store(send_error_count, std::memory_order_relaxed);
      sender_done.store(true, std::memory_order_release);
    });

    sender_ready.wait();
    std::cout << "Kernel UDP loopback benchmark; messages=" << *message_count
              << "; receive_buffer=" << receiver.receive_buffer_bytes() << " bytes\n";
    hft_bench::print_affinity(cpus, 2);

    std::vector<std::uint64_t> latencies;
    latencies.reserve(static_cast<std::size_t>(*message_count));
    std::array<std::byte, hft::feed::kWireMessageSize> receive_buffer{};
    hft::feed::SequenceTracker sequence_tracker;
    std::uint64_t datagrams = 0;
    std::uint64_t decoded = 0;
    std::uint64_t malformed = 0;
    std::uint64_t missing = 0;
    std::uint64_t duplicates = 0;
    std::uint64_t out_of_order = 0;
    auto start_time = Clock::now();
    auto last_receive_time = start_time;
    start.store(true, std::memory_order_release);

    while (true) {
      const auto datagram =
          receiver.receive(receive_buffer, std::chrono::milliseconds(10));
      if (datagram.has_value()) {
        ++datagrams;
        if (datagram->truncated) {
          ++malformed;
        } else {
          const auto message = hft::feed::decode(std::span<const std::byte>(
              receive_buffer.data(), datagram->copied_bytes));
          if (!message) {
            ++malformed;
          } else {
            ++decoded;
            const auto received_at_ns = now_ns();
            if (received_at_ns >= message.message.source_timestamp_ns) {
              latencies.push_back(received_at_ns -
                                  message.message.source_timestamp_ns);
            }
            const auto observation =
                sequence_tracker.observe(message.message.sequence);
            switch (observation.status) {
              case hft::feed::SequenceStatus::gap:
                missing += observation.missing;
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
        last_receive_time = Clock::now();
      }

      const auto now = Clock::now();
      if (sender_done.load(std::memory_order_acquire) &&
          now - last_receive_time >= std::chrono::milliseconds(20)) {
        break;
      }
      if (now - start_time >= std::chrono::seconds(30)) {
        std::cerr << "receive loop timed out after 30 seconds\n";
        break;
      }
    }

    sender.join();
    ::close(sender_socket);
    const std::vector<int> affinity_errors{
        sender_affinity_error.load(std::memory_order_relaxed),
        receiver_affinity_error};
    if (!cpus.empty()) {
      hft_bench::require_affinity_success(affinity_errors, cpus);
    }

    const auto end_time = std::max(sender_finished, last_receive_time);
    const double elapsed_seconds =
        std::chrono::duration<double>(end_time - start_time).count();
    const double throughput =
        elapsed_seconds > 0 ? static_cast<double>(decoded) / elapsed_seconds : 0;
    std::sort(latencies.begin(), latencies.end());
    const auto p50 = percentile(latencies, 0.50);
    const auto p99 = percentile(latencies, 0.99);
    const auto p999 = percentile(latencies, 0.999);
    std::cout << "Sent successfully: " << sent.load(std::memory_order_relaxed)
              << "; send errors: " << send_errors.load(std::memory_order_relaxed)
              << "; received: " << datagrams << "; decoded: " << decoded
              << "; malformed: " << malformed << "; missing sequences: "
              << missing << "; duplicates: " << duplicates
              << "; out of order: " << out_of_order << '\n'
              << "Elapsed: " << elapsed_seconds << " s\n"
              << "Receive throughput: " << throughput / 1'000'000.0
              << " million messages/s\n";
    if (p50.has_value()) {
      std::cout << "Sender-to-receiver latency (steady clock): p50 " << *p50
                << " ns, p99 " << *p99 << " ns, p99.9 " << *p999
                << " ns, max " << latencies.back() << " ns\n";
    } else {
      std::cout << "Sender-to-receiver latency: unavailable (no decoded samples)\n";
    }

    return send_errors.load(std::memory_order_relaxed) == 0 ? 0 : 1;
  } catch (const std::exception& error) {
    std::cerr << "bench_feed_handler: " << error.what() << '\n';
    return 1;
  }
}
