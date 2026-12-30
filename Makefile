# Auto-vSoC v1 SystemC TLM co-simulation backend
# Builds autovsoc-cosim (secure + ISP/LDC + remote-port bridge) and test_secure.

LIBSC ?= third_party/libsystemctlm-soc
LIBRP ?= $(LIBSC)/libremote-port
BUILD ?= build
CXX ?= g++
CC ?= gcc

CXXFLAGS ?= -std=c++17 -O2 -g -Wall -Wextra \
	-Wno-deprecated-declarations \
	-Iinclude -Isrc -I$(LIBRP) -I$(LIBSC)
CFLAGS ?= -O2 -g -I$(LIBRP) -I$(LIBSC)
LDLIBS ?= -lsystemc -lssl -lcrypto -lpthread

SECURE_SRCS := src/bootctrl_module.cpp src/crypto_engine.cpp \
	src/hsm_module.cpp src/key_vault.cpp
COSIM_SRCS := src/cosim_top.cpp

RP_C := remote-port-proto.c remote-port-sk.c safeio.c
RP_CC := remote-port-tlm.cc remote-port-tlm-memory-master.cc \
	remote-port-tlm-memory-slave.cc remote-port-tlm-wires.cc \
	remote-port-tlm-ats.cc

COSIM_OBJS := $(patsubst src/%.cpp,$(BUILD)/%.o,$(COSIM_SRCS))
SECURE_OBJS := $(patsubst src/%.cpp,$(BUILD)/%.o,$(SECURE_SRCS))
RP_OBJS := $(patsubst %.c,$(BUILD)/rp_%.o,$(RP_C)) \
	$(patsubst %.cc,$(BUILD)/rp_%.o,$(RP_CC))

BIN := $(BUILD)/autovsoc-cosim
TEST_BIN := $(BUILD)/test_secure

all: $(BIN)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_secure.o: tests/test_secure.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/rp_%.o: $(LIBRP)/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/rp_%.o: $(LIBRP)/%.cc | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BIN): $(COSIM_OBJS) $(SECURE_OBJS) $(RP_OBJS)
	$(CXX) $^ -o $@ $(LDLIBS)

$(TEST_BIN): $(SECURE_OBJS) $(BUILD)/test_secure.o
	$(CXX) $^ -o $@ $(LDLIBS)

test: $(BIN) $(TEST_BIN)
	$(TEST_BIN)

deps:
	git submodule update --init --depth 1 third_party/libsystemctlm-soc

clean:
	rm -rf $(BUILD)

.PHONY: all test deps clean
