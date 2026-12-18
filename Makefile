BUILD_DIR ?= build

build:
	cmake -S . -B $(BUILD_DIR)
	cmake --build $(BUILD_DIR) --parallel

test: build
	ctest --test-dir $(BUILD_DIR) --output-on-failure

bench: build
	./$(BUILD_DIR)/projects/1-cache-optimized-orderbook/bench_orderbook
	./$(BUILD_DIR)/projects/2-waitfree-ringbuffer/bench_ringbuffer
	./$(BUILD_DIR)/projects/3-lockfree-message-queue/bench_queue
	./$(BUILD_DIR)/projects/6-cache-optimization/bench_cache
	./$(BUILD_DIR)/projects/7-branch-prediction/bench_branch

clean:
	cmake -E rm -rf $(BUILD_DIR)

.PHONY: build test bench clean
