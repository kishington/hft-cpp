#include "branch.hpp"
#include <cstdlib>
#include <iostream>

namespace {

void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "Check failed: " << message << "\n";
    std::exit(1);
  }
}

}  // namespace

void test_branch_prediction() {
  std::cout << "Testing branch prediction techniques...\n";

  // Create test data
  uint8_t data[1000];
  for (int i = 0; i < 1000; i++) {
    data[i] = rand() % 256;
  }

  // Test unpredictable branch
  uint64_t result1 = BranchPredictor::unpredictable_branch(data, 1000);
  check(result1 > 0, "unpredictable_branch returned non-positive sum");

  // Test predictable branch
  uint64_t result2 = BranchPredictor::predictable_branch(data, 1000);
  check(result2 == result1, "predictable_branch result mismatch");

  // Test branchless computation
  uint64_t result3 = BranchPredictor::branchless_computation(data, 1000);
  check(result3 == result1, "branchless_computation result mismatch");

  // Test CMov computation
  uint64_t result4 = BranchPredictor::cmov_computation(data, 1000);
  check(result4 == result1, "cmov_computation result mismatch");

  std::cout << "✓ All branch variations produce same result\n";
}

void test_lookup_table() {
  uint8_t data[1000];
  for (int i = 0; i < 1000; i++) {
    data[i] = rand() % 256;
  }

  LookupTableOptimizer lut;
  uint64_t result = lut.process_with_lut(data, 1000);

  uint64_t expected = BranchPredictor::branchless_computation(data, 1000);
  check(result == expected, "lookup table result mismatch");

  std::cout << "✓ Lookup table optimization test passed\n";
}

void test_vectorized() {
  uint8_t data[1000];
  for (int i = 0; i < 1000; i++) {
    data[i] = rand() % 256;
  }

  uint64_t result1 = VectorizedBranch::vectorized_computation(data, 1000);
  uint64_t result2 = BranchPredictor::branchless_computation(data, 1000);
  check(result1 == result2, "vectorized_computation result mismatch");

  std::cout << "✓ Vectorized computation test passed\n";
}

void test_data_layout() {
  // Test AoS
  DataLayoutOptimizer::AoS aos_data[100];
  for (int i = 0; i < 100; i++) {
    aos_data[i].value = rand() % 256;
  }
  uint64_t aos_result =
      DataLayoutOptimizer::aos_processing(aos_data, 100);

  // Test SoA
  DataLayoutOptimizer::SoA soa_data;
  for (int i = 0; i < 100; i++) {
    soa_data.values.push_back(aos_data[i].value);
  }
  uint64_t soa_result = DataLayoutOptimizer::soa_processing(soa_data);

  check(aos_result == soa_result, "AoS and SoA results mismatch");

  std::cout << "✓ Data layout test passed\n";
}

int main() {
  test_branch_prediction();
  test_lookup_table();
  test_vectorized();
  test_data_layout();
  std::cout << "\nAll branch prediction tests passed!\n";
  return 0;
}
