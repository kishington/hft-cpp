#include "orderbook.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/utsname.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

std::uint64_t nanoseconds(Clock::duration duration) {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count());
}

std::uint64_t percentile(const std::vector<std::uint64_t>& sorted,
                         std::uint64_t numerator,
                         std::uint64_t denominator) {
  const auto index = static_cast<std::size_t>(
      static_cast<std::uint64_t>(sorted.size() - 1) * numerator / denominator);
  return sorted[index];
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

template <typename Operation>
void benchmark(const std::string& name, std::size_t operation_count,
               Operation&& operation) {
  std::vector<std::uint64_t> samples;
  samples.reserve(operation_count);
  const auto begin = Clock::now();
  for (std::size_t index = 0; index < operation_count; ++index) {
    const auto operation_begin = Clock::now();
    operation(index);
    const auto operation_end = Clock::now();
    samples.push_back(nanoseconds(operation_end - operation_begin));
  }
  const auto elapsed = Clock::now() - begin;
  std::sort(samples.begin(), samples.end());

  const double seconds = std::chrono::duration<double>(elapsed).count();
  const double throughput = static_cast<double>(operation_count) / seconds;
  std::cout << std::fixed << std::setprecision(2);
  std::cout << name << " (" << operation_count << " operations)\n";
  std::cout << "  Throughput: " << throughput / 1'000'000.0
            << " million operations/s\n";
  std::cout << "  p50: " << percentile(samples, 50, 100) << " ns\n";
  std::cout << "  p99: " << percentile(samples, 99, 100) << " ns\n";
  std::cout << "  p99.9: " << percentile(samples, 999, 1000) << " ns\n";
}

void require_success(bool result, const char* operation) {
  if (!result) {
    throw std::runtime_error(std::string("order-book ") + operation +
                             " failed during benchmark setup");
  }
}

}  // namespace

int main() {
  try {
    print_system_information();

    CacheOptimizedOrderBook book;
    constexpr std::size_t order_count = 100000;
    benchmark("Add", order_count, [&](std::size_t index) {
      const auto id = static_cast<int>(index);
      const auto price = 10050 + static_cast<int>(index % 50);
      const auto side = index % 2 == 0 ? Side::BUY : Side::SELL;
      require_success(book.add_order(id, price, 100, side), "add");
    });

    constexpr std::size_t cancel_count = order_count / 2;
    benchmark("Cancel", cancel_count, [&](std::size_t index) {
      const auto id = static_cast<int>(index * 2);
      require_success(book.cancel_order(id), "cancel");
    });

    CacheOptimizedOrderBook matching_book(10000);
    for (int id = 0; id < 10000; ++id) {
      const auto price = 11000 + id % 50;
      require_success(
          matching_book.add_order(id, price, 100, Side::SELL), "match setup");
    }

    benchmark("Market buy (10 resting orders)", 1000,
              [&](std::size_t) {
                std::vector<Trade> trades;
                matching_book.match_market_order(1000, Side::BUY, trades);
                if (trades.size() != 10) {
                  throw std::runtime_error(
                      "unexpected trade count during benchmark");
                }
              });
  } catch (const std::exception& error) {
    std::cerr << "Benchmark failed: " << error.what() << '\n';
    return 1;
  }
  return 0;
}
