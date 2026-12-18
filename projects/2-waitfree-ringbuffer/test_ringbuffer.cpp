#include "ringbuffer.hpp"

#include <atomic>
#include <cstddef>
#include <cstdlib>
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

void test_spsc_capacity_and_fifo() {
  BoundedRingBuffer<int, 16> queue;
  for (int value = 0; value < 16; ++value) {
    check(queue.push_spsc(value), "SPSC queue rejected an item before full");
  }
  check(!queue.push_spsc(99), "SPSC queue accepted an item while full");

  int value = -1;
  check(queue.pop_spsc(value) && value == 0, "SPSC FIFO head mismatch");
  check(queue.push_spsc(99), "SPSC queue did not reuse a released slot");

  for (int expected = 1; expected < 16; ++expected) {
    check(queue.pop_spsc(value) && value == expected,
          "SPSC FIFO order mismatch");
  }
  check(queue.pop_spsc(value) && value == 99, "SPSC wrapped item mismatch");
  check(!queue.pop_spsc(value), "SPSC queue returned an item while empty");
}

void test_spsc_wraparound() {
  BoundedRingBuffer<std::uint64_t, 8> queue;
  std::uint64_t value = 0;
  for (std::uint64_t expected = 0; expected < 10000; ++expected) {
    check(queue.push_spsc(expected), "SPSC push failed during wraparound");
    check(queue.pop_spsc(value) && value == expected,
          "SPSC wraparound corrupted FIFO order");
  }
}

void test_move_only_payload() {
  BoundedRingBuffer<std::unique_ptr<int>, 2> queue;
  auto sent = std::make_unique<int>(42);
  check(queue.push_spsc(std::move(sent)), "SPSC rejected move-only payload");
  check(!sent, "SPSC push did not transfer ownership");

  std::unique_ptr<int> received;
  check(queue.pop_spsc(received), "SPSC failed to pop move-only payload");
  check(received && *received == 42, "SPSC move-only payload was corrupted");
}

void test_legacy_type_alias() {
  WaitFreeRingBuffer<int, 2> queue;
  int value = 0;
  check(queue.push_spsc(7) && queue.pop_spsc(value) && value == 7,
        "legacy ring-buffer type alias is not source-compatible");
}

void test_mpmc_full_and_wraparound() {
  BoundedRingBuffer<int, 2> queue;
  int value = -1;
  check(queue.push_mpmc(1), "MPMC rejected first item");
  check(queue.push_mpmc(2), "MPMC rejected second item");
  check(!queue.push_mpmc(3), "MPMC queue accepted an item while full");
  check(queue.pop_mpmc(value) && value == 1, "MPMC FIFO head mismatch");
  check(queue.push_mpmc(3), "MPMC queue failed to reuse a released slot");
  for (int expected : {2, 3}) {
    check(queue.pop_mpmc(value) && value == expected,
          "MPMC wraparound order mismatch");
  }
  check(!queue.pop_mpmc(value), "MPMC queue returned an item while empty");
}

void test_mpmc_concurrent_integrity() {
  constexpr int producer_count = 4;
  constexpr int items_per_producer = 5000;
  constexpr int item_count = producer_count * items_per_producer;

  BoundedRingBuffer<int, 1000> queue;
  auto observed = std::make_unique<std::atomic<unsigned int>[]>(item_count);
  for (int index = 0; index < item_count; ++index) {
    observed[index].store(0, std::memory_order_relaxed);
  }

  std::atomic<int> consumed{0};
  std::atomic<bool> invalid_value{false};
  std::vector<std::thread> threads;
  threads.reserve(producer_count * 2);

  for (int producer = 0; producer < producer_count; ++producer) {
    threads.emplace_back([&, producer] {
      const int first = producer * items_per_producer;
      const int last = first + items_per_producer;
      for (int item = first; item < last; ++item) {
        while (!queue.push_mpmc(item)) {
          std::this_thread::yield();
        }
      }
    });
  }

  for (int consumer = 0; consumer < producer_count; ++consumer) {
    threads.emplace_back([&] {
      int item = -1;
      while (consumed.load(std::memory_order_relaxed) < item_count) {
        if (!queue.pop_mpmc(item)) {
          std::this_thread::yield();
          continue;
        }
        if (item < 0 || item >= item_count) {
          invalid_value.store(true, std::memory_order_relaxed);
        } else {
          observed[item].fetch_add(1, std::memory_order_relaxed);
        }
        consumed.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }

  for (auto& thread : threads) {
    thread.join();
  }

  check(!invalid_value.load(std::memory_order_relaxed),
        "MPMC returned an out-of-range item");
  check(consumed.load(std::memory_order_relaxed) == item_count,
        "MPMC lost items");
  for (int item = 0; item < item_count; ++item) {
    check(observed[item].load(std::memory_order_relaxed) == 1,
          "MPMC duplicated or lost an item");
  }
}

}  // namespace

int main() {
  try {
    test_spsc_capacity_and_fifo();
    test_spsc_wraparound();
    test_move_only_payload();
    test_legacy_type_alias();
    test_mpmc_full_and_wraparound();
    test_mpmc_concurrent_integrity();
  } catch (const std::exception& error) {
    std::cerr << "Ring buffer test failure: " << error.what() << '\n';
    return EXIT_FAILURE;
  }

  std::cout << "All ring buffer tests passed.\n";
  return EXIT_SUCCESS;
}
