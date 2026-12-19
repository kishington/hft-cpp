#pragma once

#include <cstdio>

inline int tick2trade_test_failures = 0;

#define CHECK(cond)                                                       \
  do {                                                                   \
    if (!(cond)) {                                                      \
      ++tick2trade_test_failures;                                        \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
    }                                                                   \
  } while (0)

#define CHECK_EQ(a, b)                                                  \
  do {                                                                 \
    if (!((a) == (b))) {                                              \
      ++tick2trade_test_failures;                                    \
      std::printf("FAIL %s:%d: %s == %s\n", __FILE__, __LINE__, #a, \
                   #b);                                               \
    }                                                                 \
  } while (0)
