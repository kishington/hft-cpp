#include "feed_protocol.hpp"
#include "sequence_tracker.hpp"
#include "udp_frame.hpp"

#include <array>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>

#include <rte_cycles.h>
#include <rte_eal.h>
#include <rte_errno.h>
#include <rte_ethdev.h>
#include <rte_lcore.h>
#include <rte_mbuf.h>
#include <rte_mempool.h>

namespace {

volatile std::sig_atomic_t stop_requested = 0;

void request_stop(int) { stop_requested = 1; }

struct DpdkResources {
  bool eal_initialized{false};
  bool port_configured{false};
  bool port_started{false};
  std::uint16_t port_id{0};
  rte_mempool* packet_pool{nullptr};

  ~DpdkResources() {
    if (port_started) {
      rte_eth_dev_stop(port_id);
    }
    if (port_configured) {
      rte_eth_dev_close(port_id);
    }
    if (packet_pool != nullptr) {
      rte_mempool_free(packet_pool);
    }
    if (eal_initialized) {
      rte_eal_cleanup();
    }
  }
};

void require_dpdk_success(int result, const char* operation) {
  if (result < 0) {
    throw std::runtime_error(std::string(operation) + ": " +
                             rte_strerror(rte_errno));
  }
}

}  // namespace

int main(int argc, char** argv) {
  const int consumed = rte_eal_init(argc, argv);
  if (consumed < 0) {
    std::cerr << "DPDK EAL initialization failed\n";
    return 1;
  }

  DpdkResources resources;
  resources.eal_initialized = true;
  try {
    if (argc - consumed > 1) {
      throw std::invalid_argument(
          "pass EAL options only; the first available Ethernet port is used");
    }

    bool found_port = false;
    RTE_ETH_FOREACH_DEV(resources.port_id) {
      found_port = true;
      break;
    }
    if (!found_port) {
      throw std::runtime_error(
          "no DPDK Ethernet port is available; provision a supported device or PMD");
    }

    rte_eth_dev_info device_info{};
    require_dpdk_success(rte_eth_dev_info_get(resources.port_id, &device_info),
                         "rte_eth_dev_info_get");

    constexpr unsigned int mbuf_count = 8191;
    constexpr unsigned int mbuf_cache = 256;
    int socket_id = rte_eth_dev_socket_id(resources.port_id);
    if (socket_id < 0) {
      socket_id = rte_socket_id();
    }
    resources.packet_pool = rte_pktmbuf_pool_create(
        "hft_feed_mbuf_pool", mbuf_count, mbuf_cache, 0,
        RTE_MBUF_DEFAULT_BUF_SIZE, socket_id);
    if (resources.packet_pool == nullptr) {
      throw std::runtime_error(std::string("rte_pktmbuf_pool_create: ") +
                               rte_strerror(rte_errno));
    }

    rte_eth_conf port_config{};
    require_dpdk_success(
        rte_eth_dev_configure(resources.port_id, 1, 0, &port_config),
        "rte_eth_dev_configure");
    resources.port_configured = true;

    auto receive_config = device_info.default_rxconf;
    receive_config.offloads = port_config.rxmode.offloads;
    const auto queue_socket = static_cast<unsigned int>(socket_id);
    require_dpdk_success(
        rte_eth_rx_queue_setup(resources.port_id, 0, 1024, queue_socket,
                               &receive_config, resources.packet_pool),
        "rte_eth_rx_queue_setup");
    require_dpdk_success(rte_eth_dev_start(resources.port_id),
                         "rte_eth_dev_start");
    resources.port_started = true;

    std::signal(SIGINT, request_stop);
    std::signal(SIGTERM, request_stop);
    std::cout << "DPDK poll-mode receive on port " << resources.port_id
              << "; press Ctrl-C to stop\n";

    hft::feed::SequenceTracker sequence_tracker;
    std::array<rte_mbuf*, 32> packets{};
    std::array<std::byte, 9216> frame_scratch{};
    std::uint64_t received_packets = 0;
    std::uint64_t valid_messages = 0;
    std::uint64_t malformed_packets = 0;
    std::uint64_t missing_sequences = 0;
    std::uint64_t duplicates = 0;
    std::uint64_t out_of_order = 0;
    auto next_report = rte_get_timer_cycles() + rte_get_timer_hz();

    while (stop_requested == 0) {
      const auto packet_count = rte_eth_rx_burst(
          resources.port_id, 0, packets.data(), packets.size());
      for (std::uint16_t i = 0; i < packet_count; ++i) {
        rte_mbuf* packet = packets[i];
        ++received_packets;
        const auto packet_length = rte_pktmbuf_pkt_len(packet);
        if (packet_length > frame_scratch.size()) {
          ++malformed_packets;
          rte_pktmbuf_free(packet);
          continue;
        }

        const void* packet_data = rte_pktmbuf_read(
            packet, 0, packet_length, frame_scratch.data());
        if (packet_data == nullptr) {
          ++malformed_packets;
        } else {
          const auto frame = std::span<const std::byte>(
              static_cast<const std::byte*>(packet_data), packet_length);
          const auto udp = hft::feed::udp_payload(frame);
          if (!udp) {
            ++malformed_packets;
          } else {
            const auto decoded = hft::feed::decode(udp.payload);
            if (!decoded) {
              ++malformed_packets;
            } else {
              ++valid_messages;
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
        rte_pktmbuf_free(packet);
      }

      const auto now = rte_get_timer_cycles();
      if (now >= next_report) {
        std::cerr << "packets=" << received_packets
                  << " valid=" << valid_messages
                  << " malformed=" << malformed_packets
                  << " missing_sequences=" << missing_sequences
                  << " duplicates=" << duplicates
                  << " out_of_order=" << out_of_order << '\n';
        next_report = now + rte_get_timer_hz();
      }
    }

    std::cout << "Stopped: packets=" << received_packets
              << " valid=" << valid_messages
              << " malformed=" << malformed_packets
              << " missing_sequences=" << missing_sequences
              << " duplicates=" << duplicates
              << " out_of_order=" << out_of_order << '\n';
  } catch (const std::exception& error) {
    std::cerr << "dpdk_feed_handler: " << error.what() << '\n';
    return 1;
  }
  return 0;
}
