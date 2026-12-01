CXX := g++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Wpedantic -Iinclude -MMD -MP
TARGET := os_project2
SOURCES := $(wildcard src/*.cpp)
OBJECTS := $(patsubst src/%.cpp,build/%.o,$(SOURCES))

TEST_DIR := build/tests

TEST_BINS := \
	$(TEST_DIR)/stage1_test \
	$(TEST_DIR)/stage2_test \
	$(TEST_DIR)/stage2_error_test \
	$(TEST_DIR)/stage3_replace_test \
	$(TEST_DIR)/final_edge_cases_test

.PHONY: all test clean

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CXX) $(CXXFLAGS) $^ -o $@

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build:
	mkdir -p build

$(TEST_DIR):
	mkdir -p $(TEST_DIR)

$(TEST_DIR)/stage1_test: tests/stage1_test.cpp src/stages.cpp src/protocol.cpp | $(TEST_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_DIR)/stage2_test: tests/stage2_test.cpp src/stages.cpp src/protocol.cpp | $(TEST_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_DIR)/stage2_error_test: tests/stage2_error_test.cpp src/stages.cpp src/protocol.cpp | $(TEST_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_DIR)/stage3_replace_test: tests/stage3_replace_test.cpp src/protocol.cpp | $(TEST_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_DIR)/final_edge_cases_test: tests/final_edge_cases_test.cpp src/stages.cpp src/protocol.cpp | $(TEST_DIR)
	$(CXX) $(CXXFLAGS) tests/final_edge_cases_test.cpp src/protocol.cpp -o $@

test: all $(TEST_BINS)
	@echo ""
	@echo "========== RUNNING PROJECT TESTS =========="
	@set -e; \
	for test in $(TEST_BINS); do \
		echo ""; \
		echo "Running $$test"; \
		timeout 60 ./$$test; \
	done
	@echo ""
	@echo "Running existing End-to-End test"
	timeout 90 python3 tests/e2e/test_pipeline.py ./$(TARGET)
	@echo ""
	@echo "Running all 8 expanded test groups"
	timeout 300 python3 tests/expanded/run_all.py ./$(TARGET)
	@echo ""
	@echo "========== ALL TESTS PASSED =========="

clean:
	rm -rf build $(TARGET)

-include $(OBJECTS:.o=.d)
