#include "queue.hpp"
#include "../common/benchmark_affinity.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/utsname.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::size_t payload_size = 256;
constexpr std::size_t queue_capacity = 4096;
constexpr std::size_t trial_count = 3;

using Queue = BoundedMessageQueue<payload_size, queue_capacity>;

std::int64_t steady_time_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             Clock::now().time_since_epoch())
      .count();
}

std::uint64_t duration_ns(Clock::duration duration) {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count());
}

std::uint64_t percentile(const std::vector<std::uint64_t>& sorted_samples,
                         std::uint64_t numerator,
                         std::uint64_t denominator) {
  const auto index = static_cast<std::size_t>(
      static_cast<std::uint64_t>(sorted_samples.size() - 1) * numerator /
      denominator);
  return sorted_samples[index];
}

void append_and_sort(std::vector<std::uint64_t>& destination,
                     const std::vector<std::vector<std::uint64_t>>& sources) {
  std::size_t total_size = 0;
  for (const auto& source : sources) {
    total_size += source.size();
  }
  destination.reserve(total_size);
  for (const auto& source : sources) {
    destination.insert(destination.end(), source.begin(), source.end());
  }
  std::sort(destination.begin(), destination.end());
}

void print_latency_distribution(const char* name,
                                const std::vector<std::uint64_t>& samples) {
  std::cout << name << " (" << samples.size() << " samples): p50 "
            << percentile(samples, 50, 100) << " ns, p99 "
            << percentile(samples, 99, 100) << " ns, p99.9 "
            << percentile(samples, 999, 1000) << " ns, max "
            << samples.back() << " ns\n";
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

struct TrialResult {
  double throughput_messages_per_second;
  std::vector<std::uint64_t> enqueue_latency_ns;
  std::vector<std::uint64_t> consumer_latency_ns;
};

TrialResult run_trial(std::size_t producer_count, std::size_t consumer_count,
                      std::size_t messages_per_producer,
                      const std::vector<int>& pinned_cpus) {
  Queue queue;
  const std::size_t message_count = producer_count * messages_per_producer;
  std::atomic<bool> start{false};
  std::atomic<std::size_t> consumed{0};
  std::atomic<bool> bad_message{false};
  std::vector<std::vector<std::uint64_t>> producer_samples(producer_count);
  std::vector<std::vector<std::uint64_t>> consumer_samples(consumer_count);
  for (auto& samples : producer_samples) {
    samples.reserve(messages_per_producer);
  }
  for (auto& samples : consumer_samples) {
    samples.reserve(message_count / consumer_count + 1);
  }

  std::vector<std::thread> threads;
  threads.reserve(producer_count + consumer_count);
  std::vector<int> affinity_errors(producer_count + consumer_count, 0);

  for (std::size_t producer = 0; producer < producer_count; ++producer) {
    threads.emplace_back([&, producer] {
      affinity_errors[producer] =
          hft_bench::pin_current_thread(pinned_cpus, producer);
      std::array<std::uint8_t, payload_size> payload{};
      payload.fill(static_cast<std::uint8_t>(producer + 1));
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }

      auto& samples = producer_samples[producer];
      for (std::size_t sequence = 0; sequence < messages_per_producer;
           ++sequence) {
        const auto attempt_begin = Clock::now();
        const auto timestamp = steady_time_ns();
        while (!queue.enqueue(payload.data(), payload.size(), timestamp)) {
          std::this_thread::yield();
        }
        samples.push_back(duration_ns(Clock::now() - attempt_begin));
      }
    });
  }

  for (std::size_t consumer = 0; consumer < consumer_count; ++consumer) {
    threads.emplace_back([&, consumer] {
      const auto worker_index = producer_count + consumer;
      affinity_errors[worker_index] =
          hft_bench::pin_current_thread(pinned_cpus, worker_index);
      std::array<std::uint8_t, payload_size> payload{};
      auto& samples = consumer_samples[consumer];
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }

      while (consumed.load(std::memory_order_relaxed) < message_count) {
        std::size_t length = 0;
        std::int64_t timestamp = 0;
        if (!queue.dequeue(payload.data(), payload.size(), length, timestamp)) {
          std::this_thread::yield();
          continue;
        }
        const auto received_at = steady_time_ns();
        if (length != payload_size || timestamp > received_at) {
          bad_message.store(true, std::memory_order_relaxed);
        } else {
          samples.push_back(
              static_cast<std::uint64_t>(received_at - timestamp));
        }
        consumed.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }

  const auto begin = Clock::now();
  start.store(true, std::memory_order_release);
  for (auto& thread : threads) {
    thread.join();
  }
  hft_bench::require_affinity_success(affinity_errors, pinned_cpus);
  const auto elapsed = std::chrono::duration<double>(Clock::now() - begin);
  if (bad_message.load(std::memory_order_relaxed) ||
      consumed.load(std::memory_order_relaxed) != message_count) {
    throw std::runtime_error("benchmark observed invalid queue output");
  }

  TrialResult result;
  result.throughput_messages_per_second =
      static_cast<double>(message_count) / elapsed.count();
  append_and_sort(result.enqueue_latency_ns, producer_samples);
  append_and_sort(result.consumer_latency_ns, consumer_samples);
  return result;
}

void run_configuration(const char* name, std::size_t producer_count,
                       std::size_t consumer_count,
                       std::size_t messages_per_producer,
                       const std::vector<int>& pinned_cpus) {
  std::vector<double> throughputs;
  std::vector<std::uint64_t> enqueue_samples;
  std::vector<std::uint64_t> consumer_samples;

  for (std::size_t trial = 0; trial < trial_count; ++trial) {
    TrialResult result =
        run_trial(producer_count, consumer_count, messages_per_producer,
                  pinned_cpus);
    throughputs.push_back(result.throughput_messages_per_second);
    enqueue_samples.insert(enqueue_samples.end(),
                           result.enqueue_latency_ns.begin(),
                           result.enqueue_latency_ns.end());
    consumer_samples.insert(consumer_samples.end(),
                           result.consumer_latency_ns.begin(),
                           result.consumer_latency_ns.end());
    std::cout << name << " trial " << (trial + 1) << ": "
              << std::fixed << std::setprecision(2)
              << result.throughput_messages_per_second / 1'000'000.0
              << " million messages/s\n";
  }

  std::sort(throughputs.begin(), throughputs.end());
  std::sort(enqueue_samples.begin(), enqueue_samples.end());
  std::sort(consumer_samples.begin(), consumer_samples.end());
  std::cout << name << " median throughput: "
            << throughputs[throughputs.size() / 2] / 1'000'000.0
            << " million messages/s\n";
  print_latency_distribution("Enqueue offer latency", enqueue_samples);
  print_latency_distribution("Producer timestamp to consumer", consumer_samples);
}

std::size_t parse_messages_per_producer(int argc, char** argv) {
  constexpr std::size_t default_messages = 100000;
  if (argc == 1) {
    return default_messages;
  }
  if (argc != 2) {
    throw std::invalid_argument("Usage: bench_queue [messages-per-producer]");
  }

  std::size_t value = 0;
  const std::string argument(argv[1]);
  const auto result =
      std::from_chars(argument.data(), argument.data() + argument.size(), value);
  if (result.ec != std::errc{} ||
      result.ptr != argument.data() + argument.size() || value == 0 ||
      value > std::numeric_limits<std::size_t>::max() / 2) {
    throw std::invalid_argument("message count must be a positive integer");
  }
  return value;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const auto messages_per_producer = parse_messages_per_producer(argc, argv);
    const auto pinned_cpus = hft_bench::requested_cpus(4);
    print_system_information();
    std::cout << "Payload: " << payload_size << " bytes; queue capacity: "
              << queue_capacity << "; trials: " << trial_count
              << "\n";
    hft_bench::print_affinity(pinned_cpus, 4);
    run_configuration("1P/1C", 1, 1, messages_per_producer, pinned_cpus);
    run_configuration("2P/2C", 2, 2, messages_per_producer, pinned_cpus);
  } catch (const std::exception& error) {
    std::cerr << "Benchmark failed: " << error.what() << '\n';
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
