#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <numa.h>
#include <sched.h>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

class NUMAOptimizer {
public:
  static bool is_available() noexcept { return numa_available() >= 0; }

  static int configured_nodes() noexcept {
    if (!is_available()) {
      return 0;
    }
    const int nodes = numa_num_configured_nodes();
    return nodes > 0 ? nodes : 1;
  }

  static int configured_cpus() noexcept {
    const int cpus = numa_num_configured_cpus();
    return cpus > 0 ? cpus : 1;
  }

  static int get_numa_node() noexcept {
    if (!is_available()) {
      return -1;
    }
    const int cpu = sched_getcpu();
    if (cpu < 0) {
      return -1;
    }
    return numa_node_of_cpu(cpu);
  }

  static bool set_thread_affinity(int cpu_id) noexcept {
    if (cpu_id < 0 || cpu_id >= CPU_SETSIZE) {
      return false;
    }
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(cpu_id, &cpuset);
    return sched_setaffinity(0, sizeof(cpu_set_t), &cpuset) == 0;
  }

  static bool set_current_thread_affinity(int cpu_id) noexcept {
    return set_thread_affinity(cpu_id);
  }

  static int first_cpu_on_node(int numa_node) noexcept {
    if (!is_available() || numa_node < 0 || numa_node >= configured_nodes()) {
      return -1;
    }
    struct bitmask* cpumask = numa_allocate_cpumask();
    if (cpumask == nullptr) {
      return -1;
    }
    int found = -1;
    if (numa_node_to_cpus(numa_node, cpumask) == 0) {
      const unsigned long bit_limit = cpumask->size;
      for (unsigned long cpu = 0; cpu < bit_limit; ++cpu) {
        if (numa_bitmask_isbitset(cpumask, static_cast<unsigned int>(cpu))) {
          found = static_cast<int>(cpu);
          break;
        }
      }
    }
    numa_free_cpumask(cpumask);
    return found;
  }

  static void* allocate_local(std::size_t bytes, int numa_node) noexcept {
    if (!is_available() || bytes == 0 || numa_node < 0 ||
        numa_node >= configured_nodes()) {
      return nullptr;
    }
    return numa_alloc_onnode(bytes, numa_node);
  }

  static void deallocate_local(void* ptr, std::size_t bytes) noexcept {
    if (ptr != nullptr && bytes > 0) {
      numa_free(ptr, bytes);
    }
  }
};

template <typename T>
class NUMAArray {
  static_assert(std::is_default_constructible_v<T> &&
                    std::is_nothrow_destructible_v<T>,
                "NUMAArray element type must be default constructible and "
                "nothrow destructible");

private:
  struct NodeRegion {
    T* ptr = nullptr;
    std::size_t count = 0;
    std::size_t constructed = 0;

    NodeRegion() = default;
    NodeRegion(std::size_t element_count, int numa_node) : count(element_count) {
      if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::overflow_error("NUMAArray allocation byte size overflow");
      }
      void* raw = NUMAOptimizer::allocate_local(count * sizeof(T), numa_node);
      if (raw == nullptr) {
        throw std::runtime_error("Failed to allocate NUMA memory on node");
      }
      ptr = static_cast<T*>(raw);
      try {
        // std::uninitialized_value_construct_n destroys constructed elements
        // itself if an element constructor throws before returning.
        std::uninitialized_value_construct_n(ptr, count);
        constructed = count;
      } catch (...) {
        NUMAOptimizer::deallocate_local(ptr, count * sizeof(T));
        ptr = nullptr;
        count = 0;
        throw;
      }
    }

    ~NodeRegion() { release(); }

    NodeRegion(const NodeRegion&) = delete;
    NodeRegion& operator=(const NodeRegion&) = delete;

    NodeRegion(NodeRegion&& other) noexcept
        : ptr(std::exchange(other.ptr, nullptr)),
          count(std::exchange(other.count, 0)),
          constructed(std::exchange(other.constructed, 0)) {}

    NodeRegion& operator=(NodeRegion&& other) noexcept {
      if (this != &other) {
        release();
        ptr = std::exchange(other.ptr, nullptr);
        count = std::exchange(other.count, 0);
        constructed = std::exchange(other.constructed, 0);
      }
      return *this;
    }

    void release() noexcept {
      if (ptr != nullptr) {
        std::destroy_n(ptr, constructed);
        NUMAOptimizer::deallocate_local(ptr, count * sizeof(T));
        ptr = nullptr;
        count = 0;
        constructed = 0;
      }
    }
  };

  std::vector<NodeRegion> regions_;
  std::size_t total_size_ = 0;

  void validate_node(int node) const {
    if (node < 0 || static_cast<std::size_t>(node) >= regions_.size()) {
      throw std::out_of_range("NUMA node index out of range");
    }
  }

public:
  explicit NUMAArray(std::size_t size, int nodes = -1) : total_size_(size) {
    if (size == 0) {
      throw std::invalid_argument("NUMAArray size must be positive");
    }
    if (!NUMAOptimizer::is_available()) {
      throw std::runtime_error("NUMA is not available on this host");
    }
    if (nodes == 0 || nodes < -1) {
      throw std::invalid_argument("NUMAArray node count must be positive or -1");
    }

    const int available_nodes = NUMAOptimizer::configured_nodes();
    const int target_nodes = (nodes == -1) ? available_nodes : nodes;
    if (target_nodes > available_nodes) {
      throw std::runtime_error("Requested NUMA nodes exceed configured nodes");
    }

    const std::size_t node_count = static_cast<std::size_t>(target_nodes);
    const std::size_t per_node = (size - 1) / node_count + 1;
    regions_.reserve(node_count);
    for (int node = 0; node < target_nodes; ++node) {
      regions_.emplace_back(per_node, node);
    }
  }

  ~NUMAArray() = default;

  NUMAArray(const NUMAArray&) = delete;
  NUMAArray& operator=(const NUMAArray&) = delete;
  NUMAArray(NUMAArray&&) noexcept = default;
  NUMAArray& operator=(NUMAArray&&) noexcept = default;

  T* get_node_buffer(int node) {
    validate_node(node);
    return regions_[static_cast<std::size_t>(node)].ptr;
  }

  const T* get_node_buffer(int node) const {
    validate_node(node);
    return regions_[static_cast<std::size_t>(node)].ptr;
  }

  std::size_t get_node_size(int node) const {
    validate_node(node);
    return regions_[static_cast<std::size_t>(node)].count;
  }

  int get_num_nodes() const noexcept {
    return static_cast<int>(regions_.size());
  }

  std::size_t size() const noexcept { return total_size_; }

  T& at(int node, std::size_t local_idx) {
    validate_node(node);
    NodeRegion& region = regions_[static_cast<std::size_t>(node)];
    if (local_idx >= region.count) {
      throw std::out_of_range("NUMA region index out of range");
    }
    return region.ptr[local_idx];
  }

  T& at_local(std::size_t local_idx) {
    if (regions_.empty()) {
      throw std::out_of_range("NUMAArray has no allocated regions");
    }
    int node = NUMAOptimizer::get_numa_node();
    if (node < 0 || static_cast<std::size_t>(node) >= regions_.size()) {
      node = 0;
    }
    return at(node, local_idx);
  }
};
