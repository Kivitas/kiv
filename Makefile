# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 kivitas
# Licensed under the GNU GPL v3 or later; see the LICENSE file.
#
# kiv build: Rust frontend, C++ runtime, and an x86-64 JIT on Linux/x86-64.
# Run `make help` for targets and variables.

# ---------------------------------------------------------------- user knobs
# MODE: release | debug | asan.  V=1: echo full commands.  WERROR=1: warnings are errors.
MODE    ?= release
V       ?= 0
WERROR  ?= 0
PREFIX  ?= /usr/local
DESTDIR ?=

CXX     ?= g++
CARGO   ?= cargo
# Cross builds: ARCH picks the JIT backend (x86_64 or aarch64); RUST_TARGET is the
# Rust target triple for the frontend; RUN is a command that runs a target binary,
# such as "qemu-aarch64 -L /usr/aarch64-linux-gnu". All default to native.
RUST_TARGET ?=
RUN         ?=

# ------------------------------------------------------------ output control
ifeq ($(V),1)
  Q    :=
  ECHO := @:
else
  Q    := @
  ECHO := @echo
endif

# ------------------------------------------------------------ mode settings
# Each mode gets its own object directory, so switching modes never mixes
# optimized and debug objects.
ifeq ($(MODE),release)
  OPTFLAGS     := -O2 -DNDEBUG
  SANFLAGS     :=
  CARGO_PROFILE := release
else ifeq ($(MODE),debug)
  OPTFLAGS     := -O0 -g
  SANFLAGS     :=
  CARGO_PROFILE := debug
else ifeq ($(MODE),asan)
  OPTFLAGS     := -O1 -g -fno-omit-frame-pointer
  SANFLAGS     := -fsanitize=address,undefined
  CARGO_PROFILE := debug
else
  $(error unknown MODE '$(MODE)' (use release, debug or asan))
endif

BUILD  := build/$(MODE)
TARGET := $(BUILD)/kiv

# ------------------------------------------------------------ platform
UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)
ARCH    ?= $(UNAME_M)

# ------------------------------------------------------------ C++ flags
CXXSTD   := -std=c++17
WARNINGS := -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Wold-style-cast
ifeq ($(WERROR),1)
  WARNINGS += -Werror
endif
CXXFLAGS ?=
CXXFLAGS += $(OPTFLAGS) $(SANFLAGS) $(CXXSTD) $(WARNINGS)
CPPFLAGS += -Iinclude -Iruntime -Ijit
LDLIBS   := -lpthread -ldl -lm

# ------------------------------------------------------------ sources
RUNTIME_SRC := runtime/heap.cpp runtime/vm.cpp
MAIN_SRC    := src/main.cpp
# jit.cpp is always built; it selects the real JIT or a stub with #if.
JIT_SRC     := jit/jit.cpp
JIT_ASM     :=

# The JIT needs mmap/mprotect and a code generator for the host, so it is
# enabled on Linux for x86-64 and AArch64. Other platforms build the
# interpreter alone; --jit then reports it is unavailable.
ifeq ($(UNAME_S)/$(ARCH),Linux/x86_64)
  CPPFLAGS += -DKIV_ENABLE_JIT=1
  JIT_ASM  := jit/trampoline_x86_64.S
else ifeq ($(UNAME_S)/$(ARCH),Linux/aarch64)
  CPPFLAGS += -DKIV_ENABLE_JIT=1
  JIT_ASM  := jit/trampoline_aarch64.S
endif

CXX_SRCS := $(RUNTIME_SRC) $(MAIN_SRC) $(JIT_SRC)
OBJS     := $(patsubst %.cpp,$(BUILD)/%.o,$(CXX_SRCS)) \
            $(patsubst %.S,$(BUILD)/%.o,$(JIT_ASM))
DEPS     := $(patsubst %.cpp,$(BUILD)/%.d,$(CXX_SRCS))

RUST_DIR   := frontend
RUST_OUT   := $(RUST_DIR)/target/$(if $(RUST_TARGET),$(RUST_TARGET)/)$(CARGO_PROFILE)
RUST_LIB   := $(RUST_OUT)/libkiv_frontend.a
RUST_SRCS  := $(shell find $(RUST_DIR)/src -name '*.rs' 2>/dev/null) $(RUST_DIR)/Cargo.toml $(RUST_DIR)/Cargo.lock
RUST_FLAGS := $(if $(filter release,$(CARGO_PROFILE)),--release,)

# ------------------------------------------------------------ targets
.DEFAULT_GOAL := all
.PHONY: all test test-rust test-cxx test-examples bench install uninstall clean distclean help

all: $(TARGET)  ## Build the kiv binary (default)

$(TARGET): $(OBJS) $(RUST_LIB)
	$(ECHO) "  LD      $@"
	$(Q)$(CXX) $(CXXFLAGS) $(SANFLAGS) -o $@ $(OBJS) $(RUST_LIB) $(LDLIBS)

$(RUST_LIB): $(RUST_SRCS)
	$(ECHO) "  CARGO   frontend ($(CARGO_PROFILE))"
	@command -v $(CARGO) >/dev/null 2>&1 || { echo "error: '$(CARGO)' not found; install Rust from https://rustup.rs or set CARGO=/path/to/cargo" >&2; exit 1; }
	$(Q)cd $(RUST_DIR) && $(CARGO) build --locked $(RUST_FLAGS) $(if $(RUST_TARGET),--target $(RUST_TARGET))

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(ECHO) "  CXX     $<"
	$(Q)$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(ECHO) "  AS      $<"
	$(Q)$(CXX) $(CPPFLAGS) $(SANFLAGS) -c $< -o $@

-include $(DEPS)

test: test-rust test-cxx test-examples  ## Run all tests (cargo, C++ unit tests, example scripts)

test-rust:  ## Run the Rust frontend unit tests
	$(ECHO) "  TEST    frontend"
	$(Q)cd $(RUST_DIR) && $(CARGO) test --locked

CXX_TESTS := $(BUILD)/tests/codegen_test
ifneq ($(JIT_ASM),)
  CXX_TESTS += $(BUILD)/tests/jit_test
endif

test-cxx: $(CXX_TESTS)  ## Run the C++ unit tests (encodings, translation, native execution)
	$(ECHO) "  TEST    cxx"
	$(Q)for t in $(CXX_TESTS); do $(RUN) $$t || exit 1; done

$(BUILD)/tests/codegen_test: tests/unit/codegen_test.cpp jit/codegen.h
	@mkdir -p $(dir $@)
	$(ECHO) "  CXX     $<"
	$(Q)$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ $<

# Links the trampoline so the translated code can run natively.
$(BUILD)/tests/jit_test: tests/unit/jit_test.cpp jit/codegen.h jit/translate.h $(JIT_ASM)
	@mkdir -p $(dir $@)
	$(ECHO) "  CXX     $<"
	$(Q)$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ $< $(JIT_ASM)

# KIV_RUN is the binary the scripts test. Under RUN it is a wrapper that runs the target binary.
ifeq ($(strip $(RUN)),)
  KIV_RUN := $(TARGET)
else
  KIV_RUN := $(BUILD)/kiv-run
endif

$(BUILD)/kiv-run: $(TARGET)
	@mkdir -p $(dir $@)
	$(Q)printf '#!/bin/sh\nexec %s "%s" "$$@"\n' '$(RUN)' "$(abspath $(TARGET))" > $@
	$(Q)chmod +x $@

test-examples: $(KIV_RUN)  ## Run the example scripts against the built binary
	$(Q)sh tests/run_examples.sh $(KIV_RUN)

bench: $(KIV_RUN)  ## Time the example benchmarks in bench/ with and without --jit
	$(Q)sh bench/run.sh $(KIV_RUN)

install: $(TARGET)  ## Install kiv into $(PREFIX)/bin (override with PREFIX= or DESTDIR=)
	@if [ "$(MODE)" != release ]; then echo "warning: installing a $(MODE) build" >&2; fi
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m 0755 $(TARGET) "$(DESTDIR)$(PREFIX)/bin/kiv"

uninstall:  ## Remove the installed binary
	rm -f "$(DESTDIR)$(PREFIX)/bin/kiv"

clean:  ## Remove C++ build products for every mode
	rm -rf build

distclean: clean  ## Also remove the Rust build output
	cd $(RUST_DIR) && $(CARGO) clean

help:  ## Show targets and variables
	@echo "kiv build targets:"
	@grep -hE '^[a-zA-Z_-]+:.*## ' $(MAKEFILE_LIST) | sed -E 's/:[^#]*## /\t/' | awk -F'\t' '{printf "  %-15s %s\n", $$1, $$2}'
	@echo ""
	@echo "variables (current value in brackets):"
	@echo "  MODE=release|debug|asan  [$(MODE)]"
	@echo "  V=1                      echo full commands [$(V)]"
	@echo "  WERROR=1                 warnings are errors [$(WERROR)]"
	@echo "  ARCH=x86_64|aarch64      JIT backend to build [$(ARCH)]"
	@echo "  RUST_TARGET=<triple>     Rust target for the frontend [$(RUST_TARGET)]"
	@echo "  RUN=<command>            command that runs target binaries [$(RUN)]"
	@echo "  CXX=, CARGO=, PREFIX=, DESTDIR=  [$(CXX), $(CARGO), $(PREFIX), $(DESTDIR)]"
