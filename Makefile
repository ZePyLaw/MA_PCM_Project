# MA-PCM: parallel branch-and-bound TSP with a lock-free task pool.
#
#   make              optimised build (build/)
#   make test         unit tests
#   make tsan-test    unit tests + small TSP under ThreadSanitizer (build/tsan/)
#   make asan-test    same under AddressSanitizer + UBSan (build/asan/)
#   make aba-demo     shows that test_stack detects ABA when the tag is disabled
#   make reference    builds the provided sequential programs (reference/tsptask-v4)
#   make print-flags  prints the compiler and flags (logged by the benchmarks)
#
# The sequential reference (tsp -m direct) and the parallel version are
# the same binary, so they always share the same compilation options.
# ARCH can add target options, e.g. make ARCH=-march=native
# DEFS can add macros, e.g. make BUILD=build/noalign DEFS=-DPCM_TASK_ALIGN=8

CXX      ?= g++
STD      := -std=c++20
OPT      ?= -O3
ARCH     ?=
DEFS     ?=
WARN     := -Wall -Wextra
CXXFLAGS := $(STD) $(OPT) $(ARCH) $(DEFS) $(WARN) -pthread
DEPFLAGS := -MMD -MP
BUILD    ?= build

TESTS    := test_stack test_runner test_intvecsort
BINS     := $(BUILD)/tsp $(TESTS:%=$(BUILD)/%)

.PHONY: all test clean tsan tsan-test asan asan-test aba-demo reference print-flags test-stealing

all: $(BINS)

$(BUILD)/tsp: src/main.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -o $@ $<

$(BUILD)/test_%: tests/test_%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -o $@ $<

$(BUILD):
	mkdir -p $@

-include $(BINS:%=%.d)

# TEST_ARGS_* let the sanitizer targets run smaller tests.
test: $(BINS)
	./$(BUILD)/test_stack $(TEST_ARGS_STACK)
	./$(BUILD)/test_runner $(TEST_ARGS_RUNNER)
	./$(BUILD)/test_intvecsort $(TEST_ARGS_SORT)

tsan:
	$(MAKE) BUILD=build/tsan OPT="-O1 -g -fsanitize=thread" all

tsan-test: tsan
	TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1" \
	$(MAKE) BUILD=build/tsan OPT="-O1 -g -fsanitize=thread" \
		TEST_ARGS_STACK="16 20" TEST_ARGS_RUNNER="2" TEST_ARGS_SORT="20000" test
	TSAN_OPTIONS="halt_on_error=1" ./build/tsan/tsp data/dj38.tsp -n 10 -m all -t 16 -q
	TSAN_OPTIONS="halt_on_error=1" ./build/tsan/tsp data/dj38.tsp -n 10 -m parallel -t 16 -b thread -g inline -q

asan:
	$(MAKE) BUILD=build/asan OPT="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer" all

asan-test: asan
	$(MAKE) BUILD=build/asan OPT="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
		TEST_ARGS_STACK="16 10" TEST_ARGS_RUNNER="2" TEST_ARGS_SORT="50000" test
	./build/asan/tsp data/dj38.tsp -n 11 -m all -t 16 -q

aba-demo: | $(BUILD)
	$(CXX) $(CXXFLAGS) -DPCM_DISABLE_ABA_TAG -o $(BUILD)/test_stack_notag tests/test_stack.cpp
	@echo "--- test_stack WITHOUT the ABA tag (expected to FAIL):"
	-./$(BUILD)/test_stack_notag

reference:
	$(MAKE) -C reference/tsptask-v4

print-flags:
	@echo "$(CXX) $(CXXFLAGS) ($$($(CXX) --version | head -n1))"

clean:
	rm -rf build
	-$(MAKE) -C reference/tsptask-v4 clean >/dev/null 2>&1

# Additional tests for the experimental Chase-Lev scheduler.
test-stealing: $(BUILD)/test_chase_lev $(BUILD)/test_stealing_runner
	./$(BUILD)/test_chase_lev
	./$(BUILD)/test_stealing_runner 1
