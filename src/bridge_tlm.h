#pragma once

#include <systemc>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>

#include "common/secure_mem.h"
#include "devices/bootctrl_module.h"
#include "common/ip_timing.h"
#include "tlm-extensions/genattr.h"

// Remote-port wire/device numbers must match
// qemu/include/hw/misc/autovsoc-rport.h.
enum {
    RP_DEV_HSM = 1,
    RP_DEV_TRNG = 2,
    RP_DEV_SECDEBUG = 3,
    RP_DEV_BOOTCTRL = 4,
    RP_DEV_ISP = 5,
    RP_DEV_LDC = 6,
    RP_DEV_SMMU = 100,
    RP_DEV_MEM = 20,
    RP_DEV_CTRL = 90,
    RP_WIRES_DEV = 500,
    RP_IRQ_HSM_DONE = 0,
    RP_IRQ_HSM_ERR = 1,
    RP_IRQ_HSM_ALERT = 2,
    RP_IRQ_TRNG = 3,
    RP_IRQ_SECDEBUG = 4,
    RP_IRQ_BOOTCTRL = 5,
    RP_IRQ_ISP = 6,
    RP_IRQ_LDC = 7,
    RP_IRQ_NUM = 8,
};

inline uint32_t bridge_load_le32(const unsigned char *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void bridge_store_le32(unsigned char *p, uint32_t v)
{
    p[0] = static_cast<unsigned char>(v & 0xffu);
    p[1] = static_cast<unsigned char>((v >> 8) & 0xffu);
    p[2] = static_cast<unsigned char>((v >> 16) & 0xffu);
    p[3] = static_cast<unsigned char>((v >> 24) & 0xffu);
}

// Adapts a 32-bit register-model module to a TLM target socket. QEMU proxy
// accesses are forwarded as 4-byte aligned bus accesses.
template <typename REGMOD>
struct RegTlmBridge : sc_core::sc_module {
    tlm_utils::simple_target_socket<RegTlmBridge<REGMOD>> sk;
    REGMOD *reg;
    uint64_t base;
    uint64_t size;
    std::function<void()> on_access;
    const autovsoc::TimingParams *timing;

    RegTlmBridge(sc_core::sc_module_name nm, REGMOD *r, uint64_t b,
                 uint64_t sz, std::function<void()> cb = nullptr,
                 const autovsoc::TimingParams *t = nullptr)
        : sc_core::sc_module(nm), sk("sk"), reg(r), base(b), size(sz),
          on_access(std::move(cb)), timing(t)
    {
        sk.register_b_transport(this, &RegTlmBridge::b_transport);
    }

    void b_transport(tlm::tlm_generic_payload &trans, sc_core::sc_time &delay)
    {
        uint64_t addr = trans.get_address();
        unsigned int len = trans.get_data_length();
        unsigned char *data = trans.get_data_ptr();
        tlm::tlm_command cmd = trans.get_command();

        if (cmd != tlm::TLM_READ_COMMAND && cmd != tlm::TLM_WRITE_COMMAND) {
            trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
            return;
        }
        if (!reg || len != 4 || data == nullptr) {
            trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
            return;
        }
        if (trans.get_byte_enable_ptr() != nullptr ||
            trans.get_byte_enable_length() != 0) {
            trans.set_response_status(tlm::TLM_BYTE_ENABLE_ERROR_RESPONSE);
            return;
        }
        if (trans.get_streaming_width() != 0 &&
            trans.get_streaming_width() != len) {
            trans.set_response_status(tlm::TLM_BURST_ERROR_RESPONSE);
            return;
        }
        if ((addr & 3u) || size < len || addr < base ||
            (addr - base) > (size - len)) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        uint32_t off = static_cast<uint32_t>(addr - base);
        if (cmd == tlm::TLM_READ_COMMAND) {
            uint32_t v = reg->read_reg(off);
            bridge_store_le32(data, v);
        } else {
            uint32_t v = bridge_load_le32(data);
            reg->write_reg(off, v);
        }
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
        if (on_access) {
            on_access();
        }
        delay += autovsoc::ns_delay(timing ? timing->reg_access_ns : 0.0);
    }
};

// New manifest-group register bridge: 32-bit aligned accesses with the
// requester_id carried in the negotiated TLM extension (QWP-1).
template <typename REGMOD>
struct RequesterRegTlmBridge : sc_core::sc_module {
    tlm_utils::simple_target_socket<RequesterRegTlmBridge<REGMOD>> sk;
    REGMOD *reg;
    uint64_t base;
    uint64_t size;
    std::function<void()> on_access;
    const autovsoc::TimingParams *timing;

    RequesterRegTlmBridge(sc_core::sc_module_name nm, REGMOD *r, uint64_t b,
                          uint64_t sz, std::function<void()> cb = nullptr,
                          const autovsoc::TimingParams *t = nullptr)
        : sc_core::sc_module(nm), sk("sk"), reg(r), base(b), size(sz),
          on_access(std::move(cb)), timing(t)
    {
        sk.register_b_transport(this, &RequesterRegTlmBridge::b_transport);
    }

    void b_transport(tlm::tlm_generic_payload &trans, sc_core::sc_time &delay)
    {
        uint64_t addr = trans.get_address();
        unsigned int len = trans.get_data_length();
        unsigned char *data = trans.get_data_ptr();
        tlm::tlm_command cmd = trans.get_command();

        if (cmd != tlm::TLM_READ_COMMAND && cmd != tlm::TLM_WRITE_COMMAND) {
            trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
            return;
        }
        if (!reg || len != 4 || data == nullptr) {
            trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
            return;
        }
        if (trans.get_byte_enable_ptr() != nullptr ||
            trans.get_byte_enable_length() != 0) {
            trans.set_response_status(tlm::TLM_BYTE_ENABLE_ERROR_RESPONSE);
            return;
        }
        if (trans.get_streaming_width() != 0 &&
            trans.get_streaming_width() != len) {
            trans.set_response_status(tlm::TLM_BURST_ERROR_RESPONSE);
            return;
        }
        if ((addr & 3u) || size < len || addr < base ||
            (addr - base) > (size - len)) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        genattr_extension *ga = nullptr;
        trans.get_extension(ga);
        uint16_t requester = ga ? ga->get_requester_id() : 0;
        uint32_t off = static_cast<uint32_t>(addr - base);
        if (cmd == tlm::TLM_READ_COMMAND) {
            uint32_t v = reg->read_reg_req(off, requester);
            bridge_store_le32(data, v);
        } else {
            uint32_t v = bridge_load_le32(data);
            reg->write_reg_req(off, v, requester);
        }
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
        if (on_access) {
            on_access();
        }
        delay += autovsoc::ns_delay(timing ? timing->reg_access_ns : 0.0);
    }
};

// Control target: QEMU writes a module device id to request a module reset.
class CtrlBridge : public sc_core::sc_module {
public:
    tlm_utils::simple_target_socket<CtrlBridge> sk;
    std::function<void(uint32_t)> on_reset;

    CtrlBridge(sc_core::sc_module_name nm, std::function<void(uint32_t)> cb)
        : sc_core::sc_module(nm), sk("sk"), on_reset(std::move(cb))
    {
        sk.register_b_transport(this, &CtrlBridge::b_transport);
    }

    void b_transport(tlm::tlm_generic_payload &trans, sc_core::sc_time &delay)
    {
        uint64_t addr = trans.get_address();

        if (!trans.is_write()) {
            trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
            return;
        }
        if (trans.get_byte_enable_ptr() != nullptr ||
            trans.get_byte_enable_length() != 0) {
            trans.set_response_status(tlm::TLM_BYTE_ENABLE_ERROR_RESPONSE);
            return;
        }
        if (trans.get_streaming_width() != 0 &&
            trans.get_streaming_width() != trans.get_data_length()) {
            trans.set_response_status(tlm::TLM_BURST_ERROR_RESPONSE);
            return;
        }
        if (trans.get_data_length() != 4 || addr == 0 || addr >= 256) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        if (on_reset) {
            on_reset(static_cast<uint32_t>(addr));
        }
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
        delay += sc_core::SC_ZERO_TIME;
    }
};

// SecureMemory backed by the remote-port memory slave (QEMU guest memory).
class RemoteMemory : public sc_core::sc_module,
                     public autovsoc::SecureMemory {
public:
    tlm_utils::simple_initiator_socket<RemoteMemory> init_sock;

    explicit RemoteMemory(sc_core::sc_module_name nm, uint16_t master_id = 0)
        : sc_core::sc_module(nm), init_sock("init_sock"),
          master_id_(master_id)
    {
    }

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        return xfer(addr, buf, len, false, master_id_);
    }

    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        return xfer(addr, const_cast<void *>(buf), len, true, master_id_);
    }

    bool read_as(uint32_t addr, void *buf, size_t len, uint16_t master_id)
    {
        return xfer(addr, buf, len, false, master_id);
    }

    bool write_as(uint32_t addr, const void *buf, size_t len,
                  uint16_t master_id)
    {
        return xfer(addr, const_cast<void *>(buf), len, true, master_id);
    }

private:
    bool xfer(uint64_t addr, void *buf, size_t len, bool is_write,
              uint16_t master_id)
    {
        uint8_t *p = static_cast<uint8_t *>(buf);
        const size_t chunk = 4096;

        if (len == 0) {
            return true;
        }
        if (buf == nullptr || addr > 0x100000000ULL ||
            (uint64_t)len > 0x100000000ULL - addr) {
            return false;
        }

        while (len) {
            size_t n = std::min(len, chunk);
            tlm::tlm_generic_payload trans;
            genattr_extension ga;
            sc_core::sc_time delay = sc_core::SC_ZERO_TIME;

            ga.set_master_id(master_id);
            trans.set_command(is_write ? tlm::TLM_WRITE_COMMAND
                                       : tlm::TLM_READ_COMMAND);
            trans.set_address(addr);
            trans.set_data_ptr(p);
            trans.set_data_length(n);
            trans.set_streaming_width(n);
            trans.set_byte_enable_ptr(nullptr);
            trans.set_byte_enable_length(0);
            trans.set_dmi_allowed(false);
            trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
            trans.set_extension(&ga);
            init_sock->b_transport(trans, delay);
            trans.clear_extension<genattr_extension>();
            if (trans.get_response_status() != tlm::TLM_OK_RESPONSE) {
                return false;
            }
            addr += n;
            p += n;
            len -= n;
        }
        return true;
    }

    uint16_t master_id_;
};

// SecureMemory view of a RemoteMemory tagged with a specific master id so
// QEMU can route the access through the matching DMA fabric master view.
class MasterSecureMemory : public autovsoc::SecureMemory {
public:
    MasterSecureMemory(RemoteMemory *base, uint16_t master_id)
        : base_(base), master_id_(master_id)
    {
    }

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        return base_->read_as(addr, buf, len, master_id_);
    }

    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        return base_->write_as(addr, buf, len, master_id_);
    }

private:
    RemoteMemory *base_;
    uint16_t master_id_;
};

// OtpTarget implementation using the QEMU OTP register interface at
// 0x2410_0000 (DATA/ADDR/BURN) over RemoteMemory.
class RemoteOtp : public autovsoc::OtpTarget {
public:
    explicit RemoteOtp(autovsoc::SecureMemory *m) : mem_(m) {}

    bool read_word(unsigned idx, uint32_t *val) override
    {
        uint32_t v = idx;

        if (!mem_ || !mem_->write(0x24100004u, &v, 4)) {
            return false;
        }
        if (!mem_->read(0x24100000u, &v, 4)) {
            return false;
        }
        if (val) {
            *val = v;
        }
        return true;
    }

    bool or_bits(unsigned idx, uint32_t bits) override
    {
        uint32_t v = bits;

        if (!mem_ || !mem_->write(0x24100000u, &v, 4)) {
            return false;
        }
        v = idx;
        if (!mem_->write(0x24100004u, &v, 4)) {
            return false;
        }
        v = 1;
        return mem_->write(0x24100008u, &v, 4);
    }

private:
    autovsoc::SecureMemory *mem_;
};
