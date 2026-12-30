#pragma once

#include <systemc>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>

#include "secure_mem.h"
#include "bootctrl_module.h"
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

// Adapts a 32-bit register-model module to a TLM target socket. QEMU proxy
// accesses are forwarded as 4-byte aligned bus accesses.
template <typename REGMOD>
struct RegTlmBridge : sc_core::sc_module {
    tlm_utils::simple_target_socket<RegTlmBridge<REGMOD>> sk;
    REGMOD *reg;
    uint64_t base;
    uint64_t size;
    std::function<void()> on_access;

    RegTlmBridge(sc_core::sc_module_name nm, REGMOD *r, uint64_t b,
                 uint64_t sz, std::function<void()> cb = nullptr)
        : sc_core::sc_module(nm), sk("sk"), reg(r), base(b), size(sz),
          on_access(std::move(cb))
    {
        sk.register_b_transport(this, &RegTlmBridge::b_transport);
    }

    void b_transport(tlm::tlm_generic_payload &trans, sc_core::sc_time &delay)
    {
        uint64_t addr = trans.get_address();
        unsigned int len = trans.get_data_length();
        unsigned char *data = trans.get_data_ptr();

        if (!reg || len != 4 || (addr & 3u) || addr < base ||
            addr + len > base + size) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        uint32_t off = static_cast<uint32_t>(addr - base);
        if (trans.is_read()) {
            uint32_t v = reg->read_reg(off);
            std::memcpy(data, &v, 4);
        } else if (trans.is_write()) {
            uint32_t v;
            std::memcpy(&v, data, 4);
            reg->write_reg(off, v);
        }
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
        if (on_access) {
            on_access();
        }
        delay += sc_core::SC_ZERO_TIME;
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

        if (!trans.is_write() || trans.get_data_length() != 4 ||
            addr == 0 || addr >= 256) {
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

    uint32_t read_word(unsigned idx) override
    {
        uint32_t v = idx;

        if (!mem_->write(0x24100004u, &v, 4)) {
            return 0;
        }
        if (!mem_->read(0x24100000u, &v, 4)) {
            return 0;
        }
        return v;
    }

    void or_bits(unsigned idx, uint32_t bits) override
    {
        uint32_t v = bits;

        mem_->write(0x24100000u, &v, 4);
        v = idx;
        mem_->write(0x24100004u, &v, 4);
        v = 1;
        mem_->write(0x24100008u, &v, 4);
    }

private:
    autovsoc::SecureMemory *mem_;
};
