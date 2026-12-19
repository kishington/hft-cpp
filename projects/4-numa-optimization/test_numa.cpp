#include "numa.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace {

void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "Check failed: " << message << "\n";
    std::exit(1);
  }
}

std::vector<int> process_allowed_cpus() {
  std::vector<int> cpus;
  cpu_set_t mask;
  CPU_ZERO(&mask);
  if (sched_getaffinity(0, sizeof(mask), &mask) == 0) {
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
      if (CPU_ISSET(cpu, &mask)) {
        cpus.push_back(cpu);
      }
    }
  }
  return cpus;
}

}  // namespace

void test_numa_awareness() {
  const bool available = NUMAOptimizer::is_available();
  std::cout << "NUMA available: " << (available ? "yes" : "no") << "\n";
  std::cout << "NUMA nodes configured: " << NUMAOptimizer::configured_nodes()
            << "\n";
  std::cout << "CPUs configured: " << NUMAOptimizer::configured_cpus() << "\n";

  check(NUMAOptimizer::configured_cpus() >= 1, "expected at least 1 CPU");
  if (available) {
    const int current_node = NUMAOptimizer::get_numa_node();
    std::cout << "Current thread on node: " << current_node << "\n";
    check(current_node >= 0, "expected valid NUMA node for current thread");
  }
  std::cout << "✓ NUMA awareness test passed\n";
}

void test_numa_allocation() {
  if (!NUMAOptimizer::is_available()) {
    std::cout << "NUMA allocation test skipped (NUMA unavailable)\n";
    return;
  }

  bool threw_zero_size = false;
  try {
    NUMAArray<int> invalid(0, 1);
  } catch (const std::invalid_argument&) {
    threw_zero_size = true;
  }
  check(threw_zero_size, "zero-sized NUMAArray must throw invalid_argument");

  bool threw_zero_nodes = false;
  try {
    NUMAArray<int> invalid(16, 0);
  } catch (const std::invalid_argument&) {
    threw_zero_nodes = true;
  }
  check(threw_zero_nodes, "zero-node NUMAArray must throw invalid_argument");

  const int configured = NUMAOptimizer::configured_nodes();
  bool threw_excess_nodes = false;
  try {
    NUMAArray<int> invalid(16, configured + 1);
  } catch (const std::runtime_error&) {
    threw_excess_nodes = true;
  }
  check(threw_excess_nodes,
        "requesting more nodes than configured must throw runtime_error");

  NUMAArray<int> single(1024, 1);
  check(single.get_num_nodes() == 1, "expected 1 allocated NUMA node");
  check(single.get_node_size(0) == 1024, "expected 1024 elements on node 0");

  int* node0 = single.get_node_buffer(0);
  check(node0 != nullptr, "node 0 buffer must be non-null");
  check(node0[0] == 0 && node0[1023] == 0,
        "allocated buffer must be value-initialized");
  node0[0] = 42;
  check(single.at_local(0) == 42, "at_local must read written value");

  bool threw_bad_local_idx = false;
  try {
    (void)single.at_local(1024);
  } catch (const std::out_of_range&) {
    threw_bad_local_idx = true;
  }
  check(threw_bad_local_idx,
        "out-of-range local index must throw out_of_range");

  bool threw_bad_node = false;
  try {
    (void)single.get_node_buffer(1);
  } catch (const std::out_of_range&) {
    threw_bad_node = true;
  }
  check(threw_bad_node, "out-of-range node index must throw out_of_range");

  NUMAArray<int> moved(std::move(single));
  check(moved.get_num_nodes() == 1, "moved NUMAArray must retain 1 node");
  check(single.get_num_nodes() == 0, "moved-from NUMAArray must be empty");
  check(moved.get_node_buffer(0)[0] == 42,
        "moved NUMAArray must preserve buffer contents");

  if (configured >= 2) {
    NUMAArray<int> multi(10000, 2);
    check(multi.get_num_nodes() == 2, "expected 2 allocated NUMA nodes");
    int* n0 = multi.get_node_buffer(0);
    int* n1 = multi.get_node_buffer(1);
    check(n0 != nullptr && n1 != nullptr, "multi-node buffers must be non-null");
    n0[0] = 42;
    n1[0] = 99;
    check(n0[0] == 42 && n1[0] == 99, "multi-node read/write mismatch");
  } else {
    std::cout << "Multi-node allocation check skipped (only " << configured
              << " node configured)\n";
  }

  std::cout << "✓ NUMA allocation test passed\n";
}

void test_thread_affinity() {
  const std::vector<int> cpus = process_allowed_cpus();
  if (cpus.empty()) {
    std::cout << "Thread affinity check skipped (allowed CPU mask unavailable)\n";
    return;
  }

  std::vector<std::thread> threads;
  std::vector<int> thread_nodes(4, -1);
  std::vector<int> observed_cpus(4, -1);
  std::vector<int> pin_results(4, 0);

  for (int i = 0; i < 4; ++i) {
    const int cpu_id = cpus[static_cast<std::size_t>(i) % cpus.size()];
    threads.emplace_back([i, cpu_id, &thread_nodes, &observed_cpus,
                          &pin_results]() {
      if (NUMAOptimizer::set_current_thread_affinity(cpu_id)) {
        pin_results[static_cast<std::size_t>(i)] = 1;
      }
      observed_cpus[static_cast<std::size_t>(i)] = sched_getcpu();
      thread_nodes[static_cast<std::size_t>(i)] = NUMAOptimizer::get_numa_node();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    });
  }

  for (auto& t : threads) {
    t.join();
  }

  std::cout << "Thread node assignments: ";
  for (int node : thread_nodes) {
    std::cout << node << " ";
    if (NUMAOptimizer::is_available()) {
      check(node >= 0, "worker thread reported invalid NUMA node");
    }
  }
  std::cout << "\n";

  for (std::size_t i = 0; i < pin_results.size(); ++i) {
    check(pin_results[i] == 1,
          "set_current_thread_affinity failed for an allowed CPU");
    const int expected_cpu = cpus[i % cpus.size()];
    if (observed_cpus[i] >= 0) {
      check(observed_cpus[i] == expected_cpu,
            "pinned worker ran on unexpected CPU");
    }
  }
  std::cout << "✓ Thread affinity test passed\n";
}

int main() {
  test_numa_awareness();
  test_numa_allocation();
  test_thread_affinity();
  std::cout << "\nAll NUMA tests passed!\n";
  return 0;
}
