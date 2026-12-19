#include "numa.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

class LatencyRecorder {
private:
  std::vector<uint64_t> samples;
  static constexpr std::size_t MAX_SAMPLES = 100000;

public:
  void record(uint64_t ns) {
    if (samples.size() < MAX_SAMPLES) {
      samples.push_back(ns);
    }
  }

  void report(const std::string& name) {
    if (samples.empty()) {
      return;
    }

    std::sort(samples.begin(), samples.end());
    const std::size_t n = samples.size();

    const uint64_t min_val = samples.front();
    const uint64_t max_val = samples.back();
    const uint64_t p50 = samples[n / 2];
    const uint64_t p99 = samples[n * 99 / 100];

    uint64_t sum = 0;
    for (uint64_t s : samples) {
      sum += s;
    }
    const uint64_t avg = sum / n;

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "\n" << name << ":\n";
    std::cout << "  min:    " << min_val << " ns\n";
    std::cout << "  p50:    " << p50 << " ns\n";
    std::cout << "  p99:    " << p99 << " ns\n";
    std::cout << "  max:    " << max_val << " ns\n";
    std::cout << "  Avg:    " << avg << " ns\n";
  }
};

uint64_t get_time_ns() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

void benchmark_local_vs_remote() {
  try {
    std::cout << "Benchmarking local vs remote memory access...\n";
    if (!NUMAOptimizer::is_available()) {
      std::cout << "NUMA is not available on this host\n";
      return;
    }

    const int num_nodes = NUMAOptimizer::configured_nodes();
    if (num_nodes < 2) {
      std::cout << "Need at least 2 NUMA nodes for this benchmark\n";
      return;
    }

    const int cpu0 = NUMAOptimizer::first_cpu_on_node(0);
    const int cpu1 = NUMAOptimizer::first_cpu_on_node(1);
    if (cpu0 < 0 || cpu1 < 0) {
      std::cout << "Could not resolve CPUs for NUMA nodes 0 and 1\n";
      return;
    }

    NUMAArray<uint64_t> arr(100000, num_nodes);
    LatencyRecorder local_latency, remote_latency;
    bool local_pinned = false;
    bool remote_pinned = false;
    int local_node = -1;
    int remote_node = -1;

    // Run sequentially so the two readers do not contend on node 0 memory.
    {
      std::thread local_thread([&]() {
        local_pinned = NUMAOptimizer::set_current_thread_affinity(cpu0);
        local_node = NUMAOptimizer::get_numa_node();
        if (!local_pinned || local_node != 0) {
          return;
        }
        const uint64_t* local_buf = arr.get_node_buffer(0);
        const std::size_t len = arr.get_node_size(0);

        for (std::size_t i = 0; i < 50000; ++i) {
          const uint64_t start = get_time_ns();
          volatile uint64_t val = local_buf[i % len];
          const uint64_t end = get_time_ns();
          local_latency.record(end - start);
          (void)val;
        }
      });
      local_thread.join();
    }

    if (!local_pinned || local_node != 0) {
      std::cout << "Benchmark skipped: could not pin local worker to node 0\n";
      return;
    }

    {
      std::thread remote_thread([&]() {
        remote_pinned = NUMAOptimizer::set_current_thread_affinity(cpu1);
        remote_node = NUMAOptimizer::get_numa_node();
        if (!remote_pinned || remote_node != 1) {
          return;
        }
        const uint64_t* remote_buf = arr.get_node_buffer(0);
        const std::size_t len = arr.get_node_size(0);

        for (std::size_t i = 0; i < 50000; ++i) {
          const uint64_t start = get_time_ns();
          volatile uint64_t val = remote_buf[i % len];
          const uint64_t end = get_time_ns();
          remote_latency.record(end - start);
          (void)val;
        }
      });
      remote_thread.join();
    }

    if (!remote_pinned || remote_node != 1) {
      std::cout << "Benchmark skipped: could not pin remote worker to node 1\n";
      return;
    }

    std::cout << "Note: each sample includes two steady_clock reads and "
                 "sequential stride-1 reads (likely L1/L2 cached).\n";
    local_latency.report("Local Memory Access (node 0 -> node 0)");
    remote_latency.report("Remote Memory Access (node 1 -> node 0)");
  } catch (const std::exception& e) {
    std::cerr << "Benchmark skipped: " << e.what() << "\n";
  }
}

int main() {
  std::cout << "Benchmarking NUMA optimization...\n";
  benchmark_local_vs_remote();
  std::cout << "\n✓ Benchmarks complete\n";
  return 0;
}
