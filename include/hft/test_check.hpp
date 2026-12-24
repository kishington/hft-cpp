#pragma once

#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace hft::test {

/// Prints a failure message to stderr and terminates the test process immediately.
inline void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "Check failed: " << message << "\n";
    std::exit(1);
  }
}

/// Throws std::runtime_error with message when condition is false.
inline void require(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

}  // namespace hft::test
