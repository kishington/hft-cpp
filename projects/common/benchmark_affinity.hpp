#pragma once

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#if defined(__linux__)
#include <cerrno>
#include <sched.h>
#endif

namespace hft_bench {

// Optional worker pinning configured by a comma-separated CPU list, e.g.
// HFT_BENCH_CPUS=2,4,6,7. This requests affinity; it does not isolate CPUs.
inline std::vector<int> requested_cpus(std::size_t required_workers) {
  const char* value = std::getenv("HFT_BENCH_CPUS");
  if (value == nullptr || *value == '\0') {
    return {};
  }

  const std::string input(value);
  std::vector<int> cpus;
  std::size_t begin = 0;
  while (begin < input.size()) {
    const auto end = input.find(',', begin);
    const auto token_end = end == std::string::npos ? input.size() : end;
    int cpu = -1;
    const auto parsed = std::from_chars(input.data() + begin,
                                        input.data() + token_end, cpu);
    if (token_end == begin || parsed.ec != std::errc{} ||
        parsed.ptr != input.data() + token_end || cpu < 0 ||
        std::find(cpus.begin(), cpus.end(), cpu) != cpus.end()) {
      throw std::invalid_argument(
          "HFT_BENCH_CPUS must be a comma-separated list of distinct CPU IDs");
    }
    cpus.push_back(cpu);
    if (end == std::string::npos) {
      break;
    }
    begin = end + 1;
    if (begin == input.size()) {
      throw std::invalid_argument("HFT_BENCH_CPUS has a trailing comma");
    }
  }

  if (cpus.size() < required_workers) {
    throw std::invalid_argument(
        "HFT_BENCH_CPUS needs at least " +
        std::to_string(required_workers) + " CPU IDs for this benchmark");
  }
  return cpus;
}

inline int pin_current_thread(const std::vector<int>& cpus,
                              std::size_t worker_index) noexcept {
  if (cpus.empty()) {
    return 0;
  }
#if defined(__linux__)
  if (worker_index >= cpus.size() || cpus[worker_index] >= CPU_SETSIZE) {
    return EINVAL;
  }
  cpu_set_t cpu_set;
  CPU_ZERO(&cpu_set);
  CPU_SET(cpus[worker_index], &cpu_set);
  if (sched_setaffinity(0, sizeof(cpu_set), &cpu_set) == 0) {
    return 0;
  }
  return errno;
#else
  (void)worker_index;
  return ENOTSUP;
#endif
}

inline void require_affinity_success(const std::vector<int>& errors,
                                    const std::vector<int>& cpus) {
  for (std::size_t worker = 0; worker < errors.size(); ++worker) {
    if (errors[worker] != 0) {
      throw std::system_error(errors[worker], std::generic_category(),
                              "could not pin worker to CPU " +
                                  std::to_string(cpus[worker]));
    }
  }
}

inline void print_affinity(const std::vector<int>& cpus,
                           std::size_t workers) {
  if (cpus.empty()) {
    std::cout << "Thread affinity: not requested (scheduler controlled)\n";
    return;
  }
  std::cout << "Thread affinity requested: ";
  for (std::size_t worker = 0; worker < workers; ++worker) {
    if (worker != 0) {
      std::cout << ',';
    }
    std::cout << "worker " << worker << " -> CPU " << cpus[worker];
  }
  std::cout << " (does not imply exclusive CPU isolation)\n";
}

}  // namespace hft_bench
