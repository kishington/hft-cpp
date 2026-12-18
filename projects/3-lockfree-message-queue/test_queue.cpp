#include "queue.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

void check(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void test_payload_length_and_timestamp() {
  BoundedMessageQueue<64, 8> queue;
  const std::array<std::uint8_t, 5> input{'H', 'e', 'l', 'l', 'o'};
  std::array<std::uint8_t, 64> output{};
  std::size_t length = 0;
  std::int64_t timestamp = 0;

  check(queue.approximate_size() == 0, "new queue is not empty");
  check(queue.enqueue(input.data(), input.size(), 1001),
        "valid message was rejected");
  check(queue.enqueue(nullptr, 0, 1002), "empty message was rejected");
  check(queue.approximate_size() == 2, "queue size did not increase");

  check(!queue.dequeue(output.data(), 4, length, timestamp),
        "short output buffer was accepted");
  check(queue.approximate_size() == 2,
        "short output buffer consumed a queued message");

  check(queue.dequeue(output.data(), output.size(), length, timestamp),
        "message dequeue failed");
  check(length == input.size() &&
            std::memcmp(output.data(), input.data(), input.size()) == 0 &&
            timestamp == 1001,
        "message payload, length, or timestamp was corrupted");

  check(queue.dequeue(output.data(), output.size(), length, timestamp),
        "empty message dequeue failed");
  check(length == 0 && timestamp == 1002,
        "empty message metadata was corrupted");
  check(queue.approximate_size() == 0, "queue size did not return to zero");
  check(!queue.dequeue(output.data(), output.size(), length, timestamp),
        "empty queue returned a message");
}

void test_legacy_type_alias() {
  LockFreeMessageQueue<8, 2> queue;
  const std::array<std::uint8_t, 1> input{42};
  std::array<std::uint8_t, 8> output{};
  std::size_t length = 0;
  std::int64_t timestamp = 0;
  check(queue.enqueue(input.data(), input.size(), 7),
        "legacy queue type alias rejected input");
  check(queue.dequeue(output.data(), length, timestamp) && length == 1 &&
            output[0] == 42 && timestamp == 7,
        "legacy queue type alias is not source-compatible");
}

void test_invalid_input_and_capacity() {
  BoundedMessageQueue<8, 2> queue;
  const std::array<std::uint8_t, 9> oversized{};
  const std::array<std::uint8_t, 8> valid{};
  std::array<std::uint8_t, 8> output{};
  std::size_t length = 0;
  std::int64_t timestamp = 0;

  check(!queue.enqueue(oversized.data(), oversized.size(), 1),
        "oversized message was accepted");
  check(!queue.enqueue(nullptr, 1, 2),
        "null pointer with nonzero length was accepted");
  check(queue.enqueue(valid.data(), valid.size(), 3),
        "first message was rejected");
  check(queue.enqueue(valid.data(), valid.size(), 4),
        "second message was rejected");
  check(!queue.enqueue(valid.data(), valid.size(), 5),
        "queue accepted an item while full");
  check(queue.approximate_size() == 2, "bounded capacity was not enforced");

  check(queue.dequeue(output.data(), output.size(), length, timestamp) &&
            timestamp == 3,
        "first queued message did not preserve FIFO order");
  check(queue.enqueue(valid.data(), valid.size(), 6),
        "released queue capacity was not reusable");
  check(queue.dequeue(output.data(), output.size(), length, timestamp) &&
            timestamp == 4,
        "second queued message did not preserve FIFO order");
  check(queue.dequeue(output.data(), output.size(), length, timestamp) &&
            timestamp == 6,
        "reused slot did not preserve FIFO order");
}

void test_mpmc_concurrent_integrity() {
  constexpr int producer_count = 4;
  constexpr int consumer_count = 4;
  constexpr int messages_per_producer = 3000;
  constexpr int message_count = producer_count * messages_per_producer;

  BoundedMessageQueue<sizeof(std::uint64_t), 256> queue;
  auto observed =
      std::make_unique<std::atomic<unsigned int>[]>(message_count);
  for (int index = 0; index < message_count; ++index) {
    observed[index].store(0, std::memory_order_relaxed);
  }

  std::atomic<int> consumed{0};
  std::atomic<bool> invalid_message{false};
  std::vector<std::thread> threads;
  threads.reserve(producer_count + consumer_count);

  for (int producer = 0; producer < producer_count; ++producer) {
    threads.emplace_back([&, producer] {
      for (int sequence = 0; sequence < messages_per_producer; ++sequence) {
        const auto id = static_cast<std::uint64_t>(
            producer * messages_per_producer + sequence);
        std::array<std::uint8_t, sizeof(id)> payload{};
        std::memcpy(payload.data(), &id, sizeof(id));
        const auto timestamp = static_cast<std::int64_t>(id);

        while (!queue.enqueue(payload.data(), payload.size(), timestamp)) {
          std::this_thread::yield();
        }
      }
    });
  }

  for (int consumer = 0; consumer < consumer_count; ++consumer) {
    threads.emplace_back([&] {
      std::array<std::uint8_t, sizeof(std::uint64_t)> payload{};
      while (consumed.load(std::memory_order_relaxed) < message_count) {
        std::size_t length = 0;
        std::int64_t timestamp = 0;
        if (!queue.dequeue(payload.data(), payload.size(), length, timestamp)) {
          std::this_thread::yield();
          continue;
        }

        std::uint64_t id = 0;
        if (length != sizeof(id)) {
          invalid_message.store(true, std::memory_order_relaxed);
        } else {
          std::memcpy(&id, payload.data(), sizeof(id));
          if (id >= static_cast<std::uint64_t>(message_count) ||
              timestamp != static_cast<std::int64_t>(id)) {
            invalid_message.store(true, std::memory_order_relaxed);
          } else {
            observed[id].fetch_add(1, std::memory_order_relaxed);
          }
        }
        consumed.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }

  for (auto& thread : threads) {
    thread.join();
  }

  check(!invalid_message.load(std::memory_order_relaxed),
        "concurrent queue corrupted message metadata");
  check(consumed.load(std::memory_order_relaxed) == message_count,
        "concurrent queue lost messages");
  for (int index = 0; index < message_count; ++index) {
    check(observed[index].load(std::memory_order_relaxed) == 1,
          "concurrent queue duplicated or lost a message");
  }
}

}  // namespace

int main() {
  try {
    test_payload_length_and_timestamp();
    test_invalid_input_and_capacity();
    test_legacy_type_alias();
    test_mpmc_concurrent_integrity();
  } catch (const std::exception& error) {
    std::cerr << "Message queue test failure: " << error.what() << '\n';
    return EXIT_FAILURE;
  }

  std::cout << "All message queue tests passed.\n";
  return EXIT_SUCCESS;
}
