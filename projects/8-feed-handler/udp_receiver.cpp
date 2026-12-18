#include "udp_receiver.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace hft::feed {
namespace {

[[noreturn]] void throw_socket_error(const char* operation) {
  throw std::system_error(errno, std::system_category(), operation);
}

in_addr parse_ipv4_address(const std::string& address, const char* field_name) {
  in_addr result{};
  if (::inet_pton(AF_INET, address.c_str(), &result) != 1) {
    throw std::invalid_argument(std::string("invalid IPv4 ") + field_name +
                                ": " + address);
  }
  return result;
}

}  // namespace

UdpReceiver::UdpReceiver(const UdpReceiverConfig& config) {
  if (config.receive_buffer_bytes < 0) {
    throw std::invalid_argument("receive buffer size cannot be negative");
  }

  socket_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (socket_ < 0) {
    throw_socket_error("socket");
  }

  try {
    const int reuse_address = 1;
    if (::setsockopt(socket_, SOL_SOCKET, SO_REUSEADDR, &reuse_address,
                     sizeof(reuse_address)) < 0) {
      throw_socket_error("setsockopt(SO_REUSEADDR)");
    }

    if (config.receive_buffer_bytes > 0 &&
        ::setsockopt(socket_, SOL_SOCKET, SO_RCVBUF,
                     &config.receive_buffer_bytes,
                     sizeof(config.receive_buffer_bytes)) < 0) {
      throw_socket_error("setsockopt(SO_RCVBUF)");
    }

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(config.port);
    local.sin_addr = parse_ipv4_address(config.bind_address, "bind address");
    if (::bind(socket_, reinterpret_cast<const sockaddr*>(&local),
               sizeof(local)) < 0) {
      throw_socket_error("bind");
    }

    if (config.multicast_group.has_value()) {
      ip_mreq membership{};
      membership.imr_multiaddr =
          parse_ipv4_address(*config.multicast_group, "multicast group");
      if (!IN_MULTICAST(ntohl(membership.imr_multiaddr.s_addr))) {
        throw std::invalid_argument("multicast group must be in 224.0.0.0/4");
      }
      membership.imr_interface =
          parse_ipv4_address(config.multicast_interface, "multicast interface");
      if (::setsockopt(socket_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &membership,
                       sizeof(membership)) < 0) {
        throw_socket_error("setsockopt(IP_ADD_MEMBERSHIP)");
      }
    }

    sockaddr_in bound{};
    socklen_t bound_size = sizeof(bound);
    if (::getsockname(socket_, reinterpret_cast<sockaddr*>(&bound),
                      &bound_size) < 0) {
      throw_socket_error("getsockname");
    }
    port_ = ntohs(bound.sin_port);

    socklen_t option_size = sizeof(receive_buffer_bytes_);
    if (::getsockopt(socket_, SOL_SOCKET, SO_RCVBUF, &receive_buffer_bytes_,
                     &option_size) < 0) {
      throw_socket_error("getsockopt(SO_RCVBUF)");
    }
  } catch (...) {
    close();
    throw;
  }
}

UdpReceiver::~UdpReceiver() { close(); }

UdpReceiver::UdpReceiver(UdpReceiver&& other) noexcept
    : socket_(std::exchange(other.socket_, -1)),
      port_(std::exchange(other.port_, 0)),
      receive_buffer_bytes_(std::exchange(other.receive_buffer_bytes_, 0)) {}

UdpReceiver& UdpReceiver::operator=(UdpReceiver&& other) noexcept {
  if (this != &other) {
    close();
    socket_ = std::exchange(other.socket_, -1);
    port_ = std::exchange(other.port_, 0);
    receive_buffer_bytes_ = std::exchange(other.receive_buffer_bytes_, 0);
  }
  return *this;
}

std::optional<DatagramInfo> UdpReceiver::receive(
    std::span<std::byte> buffer, std::chrono::milliseconds timeout) {
  if (socket_ < 0) {
    throw std::logic_error("receive called on a moved-from UDP receiver");
  }
  if (buffer.empty()) {
    throw std::invalid_argument("receive buffer cannot be empty");
  }
  if (timeout.count() < 0) {
    throw std::invalid_argument("receive timeout cannot be negative");
  }

  const auto try_receive = [&]() -> std::optional<DatagramInfo> {
    iovec data_vector{buffer.data(), buffer.size()};
    msghdr message{};
    message.msg_iov = &data_vector;
    message.msg_iovlen = 1;
    const ssize_t received = ::recvmsg(socket_, &message, MSG_DONTWAIT);
    if (received < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        return std::nullopt;
      }
      if (errno == EINTR) {
        return std::nullopt;
      }
      throw_socket_error("recvmsg");
    }

    const auto datagram_size = static_cast<std::size_t>(received);
    return DatagramInfo{std::min(datagram_size, buffer.size()),
                        (message.msg_flags & MSG_TRUNC) != 0 ||
                            datagram_size > buffer.size()};
  };

  const auto bounded_timeout = std::min<std::chrono::milliseconds::rep>(
      timeout.count(), INT_MAX);
  const auto timeout_deadline = std::chrono::steady_clock::now() +
                                std::chrono::milliseconds(bounded_timeout);
  while (true) {
    const auto datagram = try_receive();
    if (datagram.has_value()) {
      return datagram;
    }
    if (timeout.count() == 0) {
      return std::nullopt;
    }

    const auto deadline = timeout_deadline;
    while (true) {
      const auto now = std::chrono::steady_clock::now();
      if (now >= deadline) {
        return std::nullopt;
      }
      const auto remaining = deadline - now;
      auto wait_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                         remaining)
                         .count();
      if (std::chrono::milliseconds(wait_ms) < remaining) {
        ++wait_ms;
      }
      pollfd descriptor{socket_, POLLIN, 0};
      const int ready = ::poll(
          &descriptor, 1,
          static_cast<int>(std::clamp<std::chrono::milliseconds::rep>(
              wait_ms, 1, INT_MAX)));
      if (ready < 0) {
        if (errno == EINTR) {
          continue;
        }
        throw_socket_error("poll");
      }
      if (ready == 0) {
        return std::nullopt;
      }
      if ((descriptor.revents & POLLNVAL) != 0) {
        throw std::system_error(EBADF, std::system_category(),
                                "poll UDP socket");
      }
      if ((descriptor.revents & (POLLERR | POLLHUP)) != 0) {
        throw std::system_error(EIO, std::system_category(), "poll UDP socket");
      }
      break;
    }
  }
}

void UdpReceiver::close() noexcept {
  if (socket_ >= 0) {
    ::close(socket_);
    socket_ = -1;
  }
}

}  // namespace hft::feed
