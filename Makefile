BUILD_DIR ?= build

build:
	cmake -S . -B $(BUILD_DIR)
	cmake --build $(BUILD_DIR) --parallel

test: build
	ctest --test-dir $(BUILD_DIR) --output-on-failure

bench: build
	./$(BUILD_DIR)/projects/1-cache-optimized-orderbook/bench_orderbook
	python3 scripts/benchmark_suite.py --build-dir $(BUILD_DIR)
	./$(BUILD_DIR)/projects/6-cache-optimization/bench_cache
	./$(BUILD_DIR)/projects/7-branch-prediction/bench_branch

bench-native: build
	python3 scripts/benchmark_suite.py --build-dir $(BUILD_DIR)

clean:
	cmake -E rm -rf $(BUILD_DIR)

.PHONY: build test bench bench-native clean
