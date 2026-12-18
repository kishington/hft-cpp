#include "ringbuffer.hpp"
#include "../common/benchmark_affinity.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/utsname.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

struct Message {
  std::uint64_t sequence{};
  std::uint64_t sent_ns{};
};

std::uint64_t steady_time_ns() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          Clock::now().time_since_epoch())
          .count());
}

std::uint64_t percentile(const std::vector<std::uint64_t>& sorted_samples,
                         std::uint64_t numerator,
                         std::uint64_t denominator) {
  const auto last = sorted_samples.size() - 1;
  const auto index = static_cast<std::size_t>(
      static_cast<std::uint64_t>(last) * numerator / denominator);
  return sorted_samples[index];
}

void print_system_information() {
#if defined(__clang__)
  std::cout << "Compiler: Clang " << __clang_version__ << '\n';
#elif defined(__GNUC__)
  std::cout << "Compiler: GCC " << __VERSION__ << '\n';
#else
  std::cout << "Compiler: unknown\n";
#endif
  std::cout << "Hardware threads reported: "
            << std::thread::hardware_concurrency() << '\n';
#if defined(__linux__)
  utsname system{};
  if (uname(&system) == 0) {
    std::cout << "Kernel: " << system.sysname << ' ' << system.release << '\n';
    std::cout << "Machine: " << system.machine << '\n';
  }
#endif
}

void run_spsc_benchmark(std::uint64_t iterations,
                        const std::vector<int>& pinned_cpus) {
  BoundedRingBuffer<Message, 4096> queue;
  std::vector<std::uint64_t> latency_samples;
  latency_samples.reserve(static_cast<std::size_t>(iterations));
  std::atomic<bool> start{false};
  std::atomic<bool> sequence_error{false};
  std::vector<int> affinity_errors(2, 0);

  std::thread producer([&] {
    affinity_errors[0] = hft_bench::pin_current_thread(pinned_cpus, 0);
    while (!start.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
    for (std::uint64_t sequence = 0; sequence < iterations; ++sequence) {
      Message message{sequence, steady_time_ns()};
      while (!queue.push_spsc(std::move(message))) {
        std::this_thread::yield();
      }
    }
  });

  std::thread consumer([&] {
    affinity_errors[1] = hft_bench::pin_current_thread(pinned_cpus, 1);
    while (!start.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
    for (std::uint64_t expected = 0; expected < iterations; ++expected) {
      Message message{};
      while (!queue.pop_spsc(message)) {
        std::this_thread::yield();
      }
      if (message.sequence != expected) {
        sequence_error.store(true, std::memory_order_relaxed);
      }
      latency_samples.push_back(steady_time_ns() - message.sent_ns);
    }
  });

  const auto begin = Clock::now();
  start.store(true, std::memory_order_release);
  producer.join();
  consumer.join();
  hft_bench::require_affinity_success(affinity_errors, pinned_cpus);
  const auto elapsed = std::chrono::duration<double>(Clock::now() - begin);
  std::sort(latency_samples.begin(), latency_samples.end());

  if (sequence_error.load(std::memory_order_relaxed) ||
      latency_samples.size() != iterations) {
    throw std::runtime_error("benchmark observed invalid SPSC output");
  }

  const double throughput =
      static_cast<double>(iterations) / elapsed.count();
  std::cout << std::fixed << std::setprecision(2);
  std::cout << "Messages: " << iterations << '\n';
  std::cout << "Elapsed: " << elapsed.count() << " s\n";
  std::cout << "Throughput: " << throughput / 1'000'000.0
            << " million messages/s\n";
  std::cout << "End-to-end queue latency (steady clock):\n";
  std::cout << "  p50:   " << percentile(latency_samples, 50, 100) << " ns\n";
  std::cout << "  p99:   " << percentile(latency_samples, 99, 100) << " ns\n";
  std::cout << "  p99.9: " << percentile(latency_samples, 999, 1000) << " ns\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::uint64_t iterations = 1'000'000;
  if (argc > 2) {
    std::cerr << "Usage: bench_ringbuffer [messages]\n";
    return EXIT_FAILURE;
  }
  if (argc == 2) {
    char* end = nullptr;
    const auto parsed = std::strtoull(argv[1], &end, 10);
    if (end == argv[1] || *end != '\0' || parsed == 0 ||
        parsed > std::numeric_limits<std::size_t>::max()) {
      std::cerr << "messages must be a positive integer that fits in memory\n";
      return EXIT_FAILURE;
    }
    iterations = static_cast<std::uint64_t>(parsed);
  }

  try {
    const auto pinned_cpus = hft_bench::requested_cpus(2);
    print_system_information();
    std::cout << "SPSC bounded ring buffer benchmark\n";
    hft_bench::print_affinity(pinned_cpus, 2);
    run_spsc_benchmark(iterations, pinned_cpus);
  } catch (const std::exception& error) {
    std::cerr << "Benchmark failed: " << error.what() << '\n';
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
