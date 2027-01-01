# Auto-vSoC v1 SystemC TLM co-simulation backend
# Builds autovsoc-cosim and standalone unit/IP test binaries.

LIBSC ?= third_party/libsystemctlm-soc
LIBRP ?= $(LIBSC)/libremote-port
BUILD ?= build
CXX ?= g++
CC ?= gcc

CXXFLAGS ?= -std=c++17 -O2 -g -Wall -Wextra \
	-Wno-deprecated-declarations -MMD -MP \
	-Iinclude -Iinclude/legacy -Isrc -I$(LIBRP) -I$(LIBSC)
CFLAGS ?= -O2 -g -I$(LIBRP) -I$(LIBSC)
LDLIBS ?= -lsystemc -lssl -lcrypto -lpthread

CORE_SRCS := $(wildcard src/common/*.cpp) \
	$(wildcard src/infrastructure/*.cpp) \
	$(wildcard src/bridge/*.cpp) \
	$(wildcard src/platform/*.cpp) \
	$(wildcard src/memory/*.cpp) \
	$(wildcard src/interconnect/*.cpp) \
	$(wildcard src/smmu/*.cpp) \
	$(wildcard src/devices/*.cpp) \
	$(wildcard src/ips/isp/*.cpp) \
	$(wildcard src/ips/ldc/*.cpp) \
	$(wildcard src/ips/sip/*.cpp) \
	$(wildcard src/ips/sip/engines/*.cpp) \
	$(wildcard src/ips/video/*.cpp) \
	$(wildcard src/ips/system/*.cpp) \
	$(wildcard src/ips/npu/*.cpp) \
	$(wildcard src/ips/display/*.cpp) \
	$(wildcard src/ips/safety/*.cpp) \
	$(wildcard src/ips/hsio/*.cpp) \
	$(wildcard src/ips/peripheral/*.cpp)
COSIM_SRCS := src/cosim_top.cpp

RP_C := remote-port-proto.c remote-port-sk.c safeio.c
RP_CC := remote-port-tlm.cc remote-port-tlm-memory-master.cc \
	remote-port-tlm-memory-slave.cc remote-port-tlm-wires.cc \
	remote-port-tlm-ats.cc

CORE_OBJS := $(patsubst src/%.cpp,$(BUILD)/obj/%.o,$(CORE_SRCS))
COSIM_OBJS := $(patsubst src/%.cpp,$(BUILD)/obj/%.o,$(COSIM_SRCS))
RP_OBJS := $(patsubst %.c,$(BUILD)/rp_%.o,$(RP_C)) \
	$(patsubst %.cc,$(BUILD)/rp_%.o,$(RP_CC))

BIN := $(BUILD)/autovsoc-cosim

TEST_BINS := $(BUILD)/test_common $(BUILD)/test_secure
ifneq ($(wildcard tests/isp/test_isp.cpp),)
TEST_BINS += $(BUILD)/test_isp
endif
ifneq ($(wildcard tests/ldc/test_ldc.cpp),)
TEST_BINS += $(BUILD)/test_ldc
endif
ifneq ($(wildcard tests/sip/test_sip.cpp),)
TEST_BINS += $(BUILD)/test_sip
endif
TEST_BINS += $(BUILD)/test_platform $(BUILD)/test_manifest_drift
TEST_BINS += $(BUILD)/test_memory
TEST_BINS += $(BUILD)/test_fabric
TEST_BINS += $(BUILD)/test_smmu
TEST_BINS += $(BUILD)/test_dram
TEST_BINS += $(BUILD)/test_camera_pipeline
TEST_BINS += $(BUILD)/test_system_control
TEST_BINS += $(BUILD)/test_npu
TEST_BINS += $(BUILD)/test_display
TEST_BINS += $(BUILD)/test_sail
TEST_BINS += $(BUILD)/test_scp
TEST_BINS += $(BUILD)/test_hsio
TEST_BINS += $(BUILD)/test_peripheral

all: $(BIN)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/obj/%.o: src/%.cpp | $(BUILD)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_common.o: tests/common/test_common.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_secure.o: tests/test_secure.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

ifneq ($(wildcard tests/isp/test_isp.cpp),)
$(BUILD)/test_isp.o: tests/isp/test_isp.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@
endif

ifneq ($(wildcard tests/ldc/test_ldc.cpp),)
$(BUILD)/test_ldc.o: tests/ldc/test_ldc.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@
endif

ifneq ($(wildcard tests/sip/test_sip.cpp),)
$(BUILD)/test_sip.o: tests/sip/test_sip.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@
endif

$(BUILD)/test_platform.o: tests/platform/test_platform.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_manifest_drift.o: tests/platform/test_manifest_drift.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_memory.o: tests/memory/test_memory.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_fabric.o: tests/fabric/test_fabric.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_smmu.o: tests/smmu/test_smmu.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_dram.o: tests/memory/test_dram.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_camera_pipeline.o: tests/video/test_camera_pipeline.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_system_control.o: tests/system/test_system_control.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_npu.o: tests/npu/test_npu.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_display.o: tests/display/test_display.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_sail.o: tests/safety/test_sail.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_scp.o: tests/system/test_scp.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_hsio.o: tests/hsio/test_hsio.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_peripheral.o: tests/peripheral/test_peripheral.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/rp_%.o: $(LIBRP)/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/rp_%.o: $(LIBRP)/%.cc | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BIN): $(COSIM_OBJS) $(CORE_OBJS) $(RP_OBJS)
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_common: $(CORE_OBJS) $(BUILD)/test_common.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_secure: $(CORE_OBJS) $(BUILD)/test_secure.o
	$(CXX) $^ -o $@ $(LDLIBS)

ifneq ($(wildcard tests/isp/test_isp.cpp),)
$(BUILD)/test_isp: $(CORE_OBJS) $(BUILD)/test_isp.o
	$(CXX) $^ -o $@ $(LDLIBS)
endif

ifneq ($(wildcard tests/ldc/test_ldc.cpp),)
$(BUILD)/test_ldc: $(CORE_OBJS) $(BUILD)/test_ldc.o
	$(CXX) $^ -o $@ $(LDLIBS)
endif

ifneq ($(wildcard tests/sip/test_sip.cpp),)
$(BUILD)/test_sip: $(CORE_OBJS) $(BUILD)/test_sip.o
	$(CXX) $^ -o $@ $(LDLIBS)
endif

$(BUILD)/test_platform: $(CORE_OBJS) $(BUILD)/test_platform.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_manifest_drift: $(CORE_OBJS) $(BUILD)/test_manifest_drift.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_memory: $(CORE_OBJS) $(BUILD)/test_memory.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_fabric: $(CORE_OBJS) $(BUILD)/test_fabric.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_smmu: $(CORE_OBJS) $(BUILD)/test_smmu.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_dram: $(CORE_OBJS) $(BUILD)/test_dram.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_camera_pipeline: $(CORE_OBJS) $(BUILD)/test_camera_pipeline.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_system_control: $(CORE_OBJS) $(BUILD)/test_system_control.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_npu: $(CORE_OBJS) $(BUILD)/test_npu.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_display: $(CORE_OBJS) $(BUILD)/test_display.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_sail: $(CORE_OBJS) $(BUILD)/test_sail.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_scp: $(CORE_OBJS) $(BUILD)/test_scp.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_hsio: $(CORE_OBJS) $(BUILD)/test_hsio.o
	$(CXX) $^ -o $@ $(LDLIBS)

$(BUILD)/test_peripheral: $(CORE_OBJS) $(BUILD)/test_peripheral.o
	$(CXX) $^ -o $@ $(LDLIBS)

test: $(BIN) $(TEST_BINS)
	$(BUILD)/test_common
	$(BUILD)/test_secure
ifneq ($(wildcard tests/isp/test_isp.cpp),)
	$(BUILD)/test_isp
endif
ifneq ($(wildcard tests/ldc/test_ldc.cpp),)
	$(BUILD)/test_ldc
endif
ifneq ($(wildcard tests/sip/test_sip.cpp),)
	$(BUILD)/test_sip
endif
	$(BUILD)/test_platform
	$(BUILD)/test_manifest_drift
	$(BUILD)/test_memory
	$(BUILD)/test_fabric
	$(BUILD)/test_smmu
	$(BUILD)/test_dram
	$(BUILD)/test_camera_pipeline
	$(BUILD)/test_system_control
	$(BUILD)/test_npu
	$(BUILD)/test_display
	$(BUILD)/test_sail
	$(BUILD)/test_scp
	$(BUILD)/test_hsio
	$(BUILD)/test_peripheral

check-manifests:
	python3 tools/socmap_gen.py --check $(if $(QEMU_CHECKOUT),--require-qemu)

# Release gate: requires QEMU_CHECKOUT at manifest qemu_compat.qwp_commit
# (or baseline_commit when qwp_commit is absent).
# Usage: QEMU_CHECKOUT=<qemu-checkout> make check-manifests-release
#    or: QEMU_CHECKOUT=<qemu-checkout> python3 tools/socmap_gen.py --check --require-qemu
check-manifests-release:
	python3 tools/socmap_gen.py --check --require-qemu

deps:
	git submodule update --init --depth 1 third_party/libsystemctlm-soc

clean:
	rm -rf $(BUILD)

-include $(CORE_OBJS:.o=.d) $(COSIM_OBJS:.o=.d) $(RP_OBJS:.o=.d)
-include $(BUILD)/test_common.d $(BUILD)/test_secure.d $(BUILD)/test_isp.d \
	$(BUILD)/test_ldc.d $(BUILD)/test_sip.d $(BUILD)/test_platform.d \
	$(BUILD)/test_manifest_drift.d $(BUILD)/test_memory.d $(BUILD)/test_fabric.d \
	$(BUILD)/test_smmu.d $(BUILD)/test_dram.d $(BUILD)/test_camera_pipeline.d \
	$(BUILD)/test_system_control.d $(BUILD)/test_npu.d $(BUILD)/test_display.d \
	$(BUILD)/test_sail.d $(BUILD)/test_scp.d $(BUILD)/test_hsio.d \
	$(BUILD)/test_peripheral.d

.PHONY: all test check-manifests check-manifests-release deps clean
