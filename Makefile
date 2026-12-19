# PS5Darwin — Makefile (host build).
#
# The canonical build for the PS5 target is CMakeLists.txt (ps5-payload-sdk
# toolchain, PROSPERO). This Makefile builds and tests everything this
# environment can actually run: the host CLI (ps5darwin-host) and the unit
# tests, with g++.
#
#   make            build host CLI + tests
#   make run-demo   build + run the demo guest (output to stdout)
#   make check      build + run the test suite
#   make clean
CXX ?= g++
CXXSTD ?= -std=c++20
OPT ?= -O1 -g
WARN ?= -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare
# The hostos shim directory is FIRST on the include path so <ucontext.h>,
# <sys/syscall.h>, <asm/hwcap.h> resolve to the PS5Darwin shapes on every host.
INCLUDES := -Isrc/hostos/shims -Isrc
DEFINES := -D_GNU_SOURCE -DPS5DARWIN_VERSION='"0.1.0"'
CXXFLAGS := $(CXXSTD) $(OPT) $(WARN) $(INCLUDES) $(DEFINES) -fno-exceptions -pthread

BUILD := build
BIN := $(BUILD)/ps5darwin-host
TESTS := $(BUILD)/ps5darwin-tests

# --- PS5Droid platform/compat (unchanged from upstream) -----------------------
PD_SRCS := $(wildcard src/platform/*.cpp) $(wildcard src/compat/*.cpp)
# The PS5 display/pad backends compile only under PROSPERO (they need the
# SDK's FreeBSD headers); the host build excludes them like PS5Droid does.
ifneq (,$(findstring PROSPERO,$(CXXFLAGS)))
PD_SRCS += src/platform/ps5/display_ps5.cpp src/platform/ps5/input_ps5.cpp
endif

# --- iDroid kernel (unchanged from upstream; main.cpp/entry.S excluded: the
#     runtime front end and hostos/entry.cpp replace them on host-ISA builds) --
KERNEL_SRCS := $(filter-out src/kernel/main.cpp src/kernel/entry.S,$(wildcard src/kernel/*.cpp))

# --- PS5Darwin layers ---------------------------------------------------------
PDARWIN_SRCS := $(wildcard src/hostos/*.cpp) $(wildcard src/isa/*.cpp) \
                src/darwin/runtime.cpp \
                src/app/main.cpp

ALL_SRCS := $(PD_SRCS) $(KERNEL_SRCS) $(PDARWIN_SRCS)
OBJS := $(patsubst %.cpp,$(BUILD)/%.o,$(ALL_SRCS))

TEST_SRCS := $(wildcard tests/test_*.cpp) tests/host_main.cpp
TEST_OBJS := $(patsubst %.cpp,$(BUILD)/%.o,$(TEST_SRCS))

.PHONY: all check run-demo clean

all: $(BIN) $(TESTS)

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BIN): $(OBJS)
	$(CXX) $(CXXFLAGS) $(OBJS) -o $@ -ldl -pthread

$(BUILD)/ps5darwin-tests: $(filter-out $(BUILD)/src/app/main.o,$(OBJS)) $(TEST_OBJS)
	$(CXX) $(CXXFLAGS) $^ -o $@ -ldl -pthread

$(BUILD)/demo/prog: tools/gen_demo_guest.py
	python3 tools/gen_demo_guest.py $(BUILD)/demo

run-demo: $(BIN) $(BUILD)/demo/prog
	$(BIN) --demo $(BUILD)/demo

check: $(BIN) $(TESTS) $(BUILD)/demo/prog
	PS5DARWIN_BIN=$(realpath $(BIN)) PS5DARWIN_DEMO=$(realpath $(BUILD)/demo) $(TESTS)

clean:
	rm -rf $(BUILD)
