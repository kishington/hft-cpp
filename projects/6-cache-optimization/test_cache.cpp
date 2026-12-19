#include "cache.hpp"
#include <cstdlib>
#include <iostream>
#include <cstring>

namespace {
void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "Check failed: " << message << "\n";
    std::exit(1);
  }
}
}  // namespace

void test_cache_alignment() {
  CacheAlignedArray<int> arr(1000);
  check(arr.get_size() == 1000, "array size must be 1000");

  // Write and read
  for (size_t i = 0; i < 1000; i++) {
    arr[i] = i * 2;
  }

  for (size_t i = 0; i < 1000; i++) {
    check(arr[i] == (int)(i * 2), "array value mismatch");
  }

  std::cout << "✓ Cache alignment test passed\n";
}

void test_sequential_access() {
  CacheAlignedArray<int> arr(10000);
  for (size_t i = 0; i < arr.get_size(); i++) {
    arr[i] = i;
  }

  SequentialAccessor<int>::access_pattern(arr.data_ptr(), arr.get_size());

  std::cout << "✓ Sequential access test passed\n";
}

void test_random_access() {
  CacheAlignedArray<int> arr(64);
  for (size_t i = 0; i < arr.get_size(); i++) {
    arr[i] = static_cast<int>(i);
  }

  RandomAccessor<int> accessor(arr.get_size(), 1234);
  accessor.access_pattern(arr.data_ptr(), arr.get_size());
  check(arr[0] == 0 && arr[63] == 63, "random access values mismatch");
  std::cout << "✓ Seeded random access test passed\n";
}

void test_strided_access() {
  CacheAlignedArray<int> arr(10000);
  for (size_t i = 0; i < arr.get_size(); i++) {
    arr[i] = i;
  }

  StridedAccessor<int> accessor(64);  // Large stride
  accessor.access_pattern(arr.data_ptr(), arr.get_size());

  std::cout << "✓ Strided access test passed\n";
}

void test_prefetch() {
  CacheAlignedArray<int> arr(10000);
  for (size_t i = 0; i < arr.get_size(); i++) {
    arr[i] = i;
  }

  PrefetchedAccess<int>::access_with_prefetch(arr.data_ptr(),
                                              arr.get_size());

  std::cout << "✓ Prefetch test passed\n";
}

int main() {
  test_cache_alignment();
  test_sequential_access();
  test_random_access();
  test_strided_access();
  test_prefetch();
  std::cout << "\nAll cache tests passed!\n";
  return 0;
}
