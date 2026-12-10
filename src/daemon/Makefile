# daemon/Makefile: builds agent-traced, its static libraries, the BPF objects,
# and the tests. Modeled on libbpf-bootstrap. Run from the repository root with
# `make` (top-level Makefile) or `make -C daemon <target>`.
# Every output goes under build/daemon/ at the repository root.

DAEMON_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
OUTPUT := $(abspath $(DAEMON_DIR)/../../build/daemon)

# Tools (override on the command line, e.g. `make CLANG_TIDY=clang-tidy-19`).
CLANG ?= clang
LLVM_STRIP ?= llvm-strip
CLANG_FORMAT ?= clang-format
# clang-tidy 18 (Ubuntu 24.04 default) cannot parse libstdc++'s <expected>;
# 19 is the first version that can (DECISION.md DEC-006).
CLANG_TIDY ?= clang-tidy-19
BEAR ?= bear
PKG_CONFIG ?= pkg-config

ARCH := $(shell uname -m | sed -e 's/x86_64/x86/' -e 's/aarch64/arm64/' \
	-e 's/ppc64le/powerpc/' -e 's/riscv64/riscv/' -e 's/loongarch64/loongarch/')

# Third-party code (git submodules) and its outputs.
LIBBPF_SRC := external/libbpf/src
BPFTOOL_SRC := external/bpftool/src
LIBBPF_OUT := $(OUTPUT)/libbpf
LIBBPF_OBJ := $(LIBBPF_OUT)/libbpf.a
BPFTOOL_OUT := $(OUTPUT)/bpftool
BPFTOOL := $(BPFTOOL_OUT)/bootstrap/bpftool

# Generated files.
VMLINUX_DIR := $(OUTPUT)/vmlinux
VMLINUX_H := $(VMLINUX_DIR)/vmlinux.h
BPF_OUT := $(OUTPUT)/bpf
SKEL_DIR := $(OUTPUT)/skel
GEN_DIR := $(OUTPUT)/gen
VERSION_H := $(GEN_DIR)/agent_traced_version.h
PROTO_DIR := $(abspath $(DAEMON_DIR)/../proto)
PROTO_GEN := $(OUTPUT)/proto
OBJ_DIR := $(OUTPUT)/obj
TEST_OUT := $(OUTPUT)/tests

# Our sources.
BPF_SRCS := $(wildcard src/bpf/*.bpf.c)
COMMON_SRCS := $(wildcard lib/common/*.cpp)
PROBES_SRCS := $(wildcard src/probes/*.cpp)
CORE_SRCS := $(wildcard lib/enrich/*.cpp lib/store/*.cpp lib/session/*.cpp lib/rules/*.cpp)
API_SRCS := $(wildcard src/api/*.cpp)
# CON-daemon-api schema and the vendored google/rpc protos (proto/README.md).
PROTO_FILES := agenttrace/v1/daemon.proto google/rpc/status.proto google/rpc/error_details.proto
PROTO_CCS := $(foreach f,$(PROTO_FILES),$(PROTO_GEN)/$(f:.proto=.pb.cc) $(PROTO_GEN)/$(f:.proto=.grpc.pb.cc))
PROTO_HDRS := $(PROTO_CCS:.cc=.h)
MAIN_SRCS := src/main.cpp
UNIT_TEST_SRCS := $(wildcard tests/unit/*.cpp)
PRIV_TEST_SRCS := $(wildcard tests/privileged/*.cpp)

obj = $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(1))
BPF_OBJS := $(patsubst src/bpf/%.bpf.c,$(BPF_OUT)/%.bpf.o,$(BPF_SRCS))
SKELS := $(patsubst src/bpf/%.bpf.c,$(SKEL_DIR)/%.skel.h,$(BPF_SRCS))
COMMON_OBJS := $(call obj,$(COMMON_SRCS))
PROBES_OBJS := $(call obj,$(PROBES_SRCS))
CORE_OBJS := $(call obj,$(CORE_SRCS))
API_OBJS := $(call obj,$(API_SRCS))
PROTO_OBJS := $(patsubst $(PROTO_GEN)/%.cc,$(OBJ_DIR)/proto/%.o,$(PROTO_CCS))
MAIN_OBJS := $(call obj,$(MAIN_SRCS))
UNIT_TEST_OBJS := $(call obj,$(UNIT_TEST_SRCS))
PRIV_TEST_OBJS := $(call obj,$(PRIV_TEST_SRCS))
ALL_CXX_OBJS := $(COMMON_OBJS) $(CORE_OBJS) $(API_OBJS) $(PROBES_OBJS) $(MAIN_OBJS) 	$(UNIT_TEST_OBJS) $(PRIV_TEST_OBJS)

LIBCOMMON := $(OUTPUT)/libcommon.a
LIBPROBES := $(OUTPUT)/libprobes.a
LIBCORE := $(OUTPUT)/libcore.a
LIBPROTO := $(OUTPUT)/libproto.a
DAEMON_BIN := $(OUTPUT)/agent-traced
UNIT_TEST_BIN := $(TEST_OUT)/unit_tests
PRIV_TEST_BIN := $(TEST_OUT)/privileged_tests

# Recursively expanded on purpose: evaluated only by the rules that use them,
# so `sudo make test-privileged` runs none of these commands.
VERSION = $(shell git describe --tags --always --dirty 2>/dev/null || echo 0.0.0-dev)
CLANG_BPF_SYS_INCLUDES = $(shell $(CLANG) -v -E - </dev/null 2>&1 \
	| sed -n '/<...> search starts here:/,/End of search list./{ s| \(/.*\)|-idirafter \1|p }')
GTEST_CFLAGS = $(patsubst -I%,-isystem %,$(shell $(PKG_CONFIG) --cflags gtest_main))
GTEST_LIBS = $(shell $(PKG_CONFIG) --libs gtest_main)
BPF_LIBS = $(shell $(PKG_CONFIG) --libs libelf zlib)
RPC_CFLAGS = $(patsubst -I%,-isystem %,$(shell $(PKG_CONFIG) --cflags grpc++ protobuf sqlite3 tomlplusplus))
RPC_LIBS = $(shell $(PKG_CONFIG) --libs grpc++ protobuf sqlite3 tomlplusplus)
GRPC_CPP_PLUGIN ?= $(shell which grpc_cpp_plugin)
PROTOC ?= protoc

# Our flags. -Werror -pedantic apply only to our code; external and generated
# headers come in through -isystem.
BPF_CFLAGS := -g -O2 -target bpf -D__TARGET_ARCH_$(ARCH) -Wall
BPF_INCLUDES = -Ilib -isystem $(VMLINUX_DIR) -isystem $(LIBBPF_OUT) $(CLANG_BPF_SYS_INCLUDES)
CXXFLAGS := -std=c++23 -O2 -g -Wall -Wextra -Werror -pedantic
CPPFLAGS := -MMD -MP -Ilib -Isrc -isystem $(LIBBPF_OUT) -isystem $(SKEL_DIR) -isystem $(GEN_DIR) 	-isystem $(PROTO_GEN)
LDFLAGS :=
LDLIBS :=

# libbpf and bpftool build with their own flags: ours are cleared on their
# command line so that nothing set here (or on our command line) leaks in.
CLEAR_FLAGS := CXXFLAGS= CPPFLAGS= LDFLAGS= LDLIBS= BPF_CFLAGS=

ifeq ($(V),1)
  Q =
  msg =
else
  Q = @
  msg = @printf '  %-8s %s\n' "$(1)" "$(patsubst $(OUTPUT)/%,build/daemon/%,$(2))";
endif

.DELETE_ON_ERROR:
# BPF objects are intermediates of the skeleton rule; keep them so that an
# unchanged tree rebuilds nothing.
.SECONDARY: $(BPF_OBJS)
.PHONY: all test build-tests test-privileged fmt fmt-check lint compile-db clean FORCE

all: $(DAEMON_BIN)

# --- third-party ---------------------------------------------------------

$(LIBBPF_OBJ): $(wildcard $(LIBBPF_SRC)/*.[ch] $(LIBBPF_SRC)/Makefile)
	$(call msg,LIB,$@)
	$(Q)mkdir -p $(LIBBPF_OUT)
	$(Q)$(MAKE) --silent -C $(LIBBPF_SRC) BUILD_STATIC_ONLY=1 OBJDIR=$(LIBBPF_OUT)/obj \
		DESTDIR=$(LIBBPF_OUT) INCLUDEDIR= LIBDIR= UAPIDIR= $(CLEAR_FLAGS) install

$(BPFTOOL):
	$(call msg,BPFTOOL,$@)
	$(Q)mkdir -p $(BPFTOOL_OUT)
	$(Q)$(MAKE) --silent -C $(BPFTOOL_SRC) ARCH= CROSS_COMPILE= OUTPUT=$(BPFTOOL_OUT)/ \
		$(CLEAR_FLAGS) bootstrap

# --- generated -----------------------------------------------------------

$(VMLINUX_H): $(BPFTOOL)
	$(call msg,VMLINUX,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(BPFTOOL) btf dump file /sys/kernel/btf/vmlinux format c > $@

$(BPF_OUT)/%.bpf.o: src/bpf/%.bpf.c $(LIBBPF_OBJ) $(VMLINUX_H)
	$(call msg,BPF,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(CLANG) $(BPF_CFLAGS) $(BPF_INCLUDES) -MMD -MP -c $< -o $@
	$(Q)$(LLVM_STRIP) -g $@

$(SKEL_DIR)/%.skel.h: $(BPF_OUT)/%.bpf.o $(BPFTOOL)
	$(call msg,SKEL,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(BPFTOOL) gen skeleton $< > $@

# Rewritten only when the version string changes, so an unchanged tree
# rebuilds nothing.
$(VERSION_H): FORCE
	$(Q)mkdir -p $(@D)
	$(Q)printf '%s\n' '// Generated by src/daemon/Makefile; do not edit.' '#pragma once' \
		'#include <string_view>' 'namespace agenttrace {' \
		'inline constexpr std::string_view kVersion = "$(VERSION)";' \
		'}  // namespace agenttrace' > $@.tmp
	$(Q)if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

FORCE:

# protoc writes every generated file of the set in one run.
$(PROTO_CCS) $(PROTO_HDRS) &: $(addprefix $(PROTO_DIR)/,$(PROTO_FILES))
	$(call msg,PROTOC,$(PROTO_GEN))
	$(Q)mkdir -p $(PROTO_GEN)
	$(Q)$(PROTOC) -I $(PROTO_DIR) --cpp_out=$(PROTO_GEN) --grpc_out=$(PROTO_GEN) 		--plugin=protoc-gen-grpc=$(GRPC_CPP_PLUGIN) $(PROTO_FILES)

# Generated code is not ours: no -Werror/-pedantic, warnings off.
$(OBJ_DIR)/proto/%.o: $(PROTO_GEN)/%.cc $(PROTO_HDRS)
	$(call msg,CXX,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) -std=c++23 -O2 -g -w -isystem $(PROTO_GEN) $(RPC_CFLAGS) -c $< -o $@

# --- our code ------------------------------------------------------------

$(OBJ_DIR)/%.o: %.cpp
	$(call msg,CXX,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(MAIN_OBJS): $(VERSION_H)
$(PROBES_OBJS): $(SKELS) $(LIBBPF_OBJ)
$(CORE_OBJS) $(API_OBJS) $(PROBES_OBJS) $(MAIN_OBJS) $(UNIT_TEST_OBJS) $(PRIV_TEST_OBJS): 	$(PROTO_HDRS)
$(CORE_OBJS) $(API_OBJS) $(PROBES_OBJS) $(MAIN_OBJS) $(UNIT_TEST_OBJS) $(PRIV_TEST_OBJS): 	CPPFLAGS += $(RPC_CFLAGS)
$(UNIT_TEST_OBJS) $(PRIV_TEST_OBJS): CPPFLAGS += $(GTEST_CFLAGS)
$(UNIT_TEST_OBJS): CPPFLAGS += -DAGENT_TRACE_SOURCE_DIR=\"$(abspath .)\"

$(LIBCOMMON): $(COMMON_OBJS)
	$(call msg,AR,$@)
	$(Q)rm -f $@ && $(AR) rcs $@ $^

$(LIBPROBES): $(PROBES_OBJS)
	$(call msg,AR,$@)
	$(Q)rm -f $@ && $(AR) rcs $@ $^

$(LIBCORE): $(CORE_OBJS)
	$(call msg,AR,$@)
	$(Q)rm -f $@ && $(AR) rcs $@ $^

$(LIBPROTO): $(PROTO_OBJS)
	$(call msg,AR,$@)
	$(Q)rm -f $@ && $(AR) rcs $@ $^

$(DAEMON_BIN): $(MAIN_OBJS) $(API_OBJS) $(LIBPROBES) $(LIBCORE) $(LIBPROTO) $(LIBCOMMON) 		$(LIBBPF_OBJ)
	$(call msg,LD,$@)
	$(Q)$(CXX) $(LDFLAGS) $^ $(BPF_LIBS) $(RPC_LIBS) $(LDLIBS) -o $@

# --- tests ---------------------------------------------------------------

$(UNIT_TEST_BIN): $(UNIT_TEST_OBJS) $(API_OBJS) $(LIBCORE) $(LIBPROTO) $(LIBCOMMON)
	$(call msg,LD,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $^ $(GTEST_LIBS) $(RPC_LIBS) $(LDLIBS) -o $@

$(PRIV_TEST_BIN): $(PRIV_TEST_OBJS) $(LIBPROBES) $(LIBCORE) $(LIBPROTO) $(LIBCOMMON) $(LIBBPF_OBJ)
	$(call msg,LD,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $^ $(GTEST_LIBS) $(BPF_LIBS) $(RPC_LIBS) $(LDLIBS) -o $@

test: $(UNIT_TEST_BIN)
	$(UNIT_TEST_BIN)

build-tests: $(DAEMON_BIN) $(UNIT_TEST_BIN) $(PRIV_TEST_BIN)

# Runs only what build-tests built and builds nothing, so sudo never creates
# root-owned files. Fails if the binary is missing or older than its sources.
PRIV_TEST_INPUTS := Makefile lib src tests/privileged $(PROTO_DIR)
test-privileged:
	@if [ ! -x "$(PRIV_TEST_BIN)" ] || \
		[ -n "$$(find $(PRIV_TEST_INPUTS) -newer "$(PRIV_TEST_BIN)" -print -quit)" ]; then \
		echo "test-privileged: run 'make build-tests' first" >&2; exit 1; \
	fi
	$(PRIV_TEST_BIN)

# --- format and lint -----------------------------------------------------

FMT_SRCS = $(shell find lib src tests -type f \( -name '*.cpp' -o -name '*.h' -o -name '*.c' \) | sort)
LINT_SRCS := $(COMMON_SRCS) $(CORE_SRCS) $(API_SRCS) $(PROBES_SRCS) $(MAIN_SRCS)

fmt:
	$(CLANG_FORMAT) -i $(FMT_SRCS)

fmt-check:
	$(CLANG_FORMAT) --dry-run --Werror $(FMT_SRCS)

# Recompiles our objects under bear to record every compile command.
compile-db: $(SKELS) $(VERSION_H) $(LIBBPF_OBJ) $(PROTO_HDRS)
	$(call msg,BEAR,$(OUTPUT)/compile_commands.json)
	$(Q)rm -f $(ALL_CXX_OBJS)
	$(Q)$(BEAR) --output $(OUTPUT)/compile_commands.json -- \
		$(MAKE) --no-print-directory $(ALL_CXX_OBJS)

lint: compile-db
	$(CLANG_TIDY) -p $(OUTPUT) --quiet $(LINT_SRCS)

clean:
	rm -rf $(OUTPUT)

-include $(ALL_CXX_OBJS:.o=.d) $(BPF_OBJS:.o=.d)
