#include "ips/sip/sip_ip.h"

#include "common/secure_buffer.h"
#include "ips/sip/engines/crypto_engine.h"
#include <cstring>
#include <vector>

namespace autovsoc {

namespace {
const TimingParams &zero_timing()
{
    static const TimingParams kZero;
    return kZero;
}

bool fits_32bit(uint64_t end)
{
    return end <= 0x100000000ULL;
}
} // namespace

HsmModule::HsmModule(sc_core::sc_module_name nm, SecureMemory *m,
                     const SipTimingParams *timing, TraceSink *trace)
    : sc_core::sc_module(nm), mem(m), timing_(timing), trace_(trace)
{
    SC_THREAD(command_worker);
}

void HsmModule::trace(TraceEvent ev, uint32_t gen, uint32_t op, uint64_t addr,
                      uint32_t bytes, uint32_t result) const
{
    if (trace_ && trace_->enabled()) {
        TraceRecord rec{ev, "sip", gen, op, addr, bytes, result};
        trace_->emit(rec);
    }
}

void HsmModule::reset()
{
    trace(TraceEvent::ResetAssert, sched_.generation(), 0);
    sched_.reset();
    bank_.reset();
    irq_.reset();
    security_event_ = 0;
    kv_.zeroize();
    last_error_ = 0;
    last_job_time_ = sc_core::SC_ZERO_TIME;
    if (on_irq_change) {
        on_irq_change();
    }
    trace(TraceEvent::ResetComplete, sched_.generation(), 0);
}

uint32_t HsmModule::capability() const
{
    uint32_t cap = AUTOVSOC_SEC_CAP_SHA256 | AUTOVSOC_SEC_CAP_HMAC |
                   AUTOVSOC_SEC_CAP_AES128_CTR |
                   AUTOVSOC_SEC_CAP_AES256_CTR |
                   AUTOVSOC_SEC_CAP_AES_CMAC;
    if (ecdsa_.supported()) {
        cap |= AUTOVSOC_SEC_CAP_ECDSA_P256;
    }
    return cap;
}

uint32_t HsmModule::read_reg(uint32_t off)
{
    switch (off) {
    case 0x04: return capability();
    case 0x2c: return irq_.status();
    case 0x30: return irq_.enable();
    case 0x34: return 0;
    case 0x38: return security_event_;
    default: return bank_.read(off);
    }
}

void HsmModule::write_reg(uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x08:
        bank_.control = val;
        if (val & 2u) {
            security_event_ |= 1u;
            irq_.latch(1u << SipRegisterBank::kIrqAlert);
            if (on_irq_change) {
                on_irq_change();
            }
        }
        break;
    case 0x10:
        run_command(val);
        break;
    case 0x30:
        irq_.set_enable(val & 7u);
        if (on_irq_change) {
            on_irq_change();
        }
        break;
    case 0x34:
        irq_.clear_w1c(val & 7u);
        if (val & 4u) {
            security_event_ &= ~1u;
        }
        if (irq_.status() == 0 &&
            (sched_.state() == IpJobState::Done ||
             sched_.state() == IpJobState::Error)) {
            sched_.to_idle();
        }
        if (on_irq_change) {
            on_irq_change();
        }
        break;
    default:
        bank_.write(off, val);
        break;
    }
}

bool HsmModule::wait_current(const sc_core::sc_time &d, uint32_t gen)
{
    if (d != sc_core::SC_ZERO_TIME) {
        wait(d);
    }
    return sched_.current(gen);
}

bool HsmModule::hmac_boot(unsigned slot, const uint8_t *msg, size_t len,
                          uint8_t out[32]) const
{
    // Serialization rule: unavailable while a SIP command is in flight or
    // the module is in Reset.
    if (sched_.state() == IpJobState::Reset ||
        sched_.state() == IpJobState::Accepted ||
        sched_.state() == IpJobState::Busy) {
        return false;
    }
    SecureBuffer key(KeyVault::kMaxKey);
    size_t klen = 0;
    if (!kv_.get(slot, key.data(), &klen)) {
        return false;
    }
    return CryptoEngine::hmac_sha256(key.data(), klen, msg, len, out);
}

HsmModule::ExecResult HsmModule::execute(const SipJobContext &ctx, bool timed)
{
    const TimingParams &tp = timing_ ? *timing_ : zero_timing();
    const uint32_t cmd = ctx.cmd;
    const uint32_t slot = ctx.key_slot;
    const uint32_t len = ctx.length;
    uint32_t rc = AUTOVSOC_SEC_RES_OK;
    uint64_t read_bytes = 0;
    uint64_t write_bytes = 0;
    double work_units = 0;
    bool processing_executed = false;

    auto cancelled = [&]() { return ExecResult{0, true}; };

    // Phase 1: validation and command-specific read/write size planning.
    switch (cmd) {
    case AUTOVSOC_SEC_HSM_CMD_LOAD_KEY:
        if (slot >= KeyVault::kSlots) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
        } else if (len == 0 || len > KeyVault::kMaxKey) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
        } else {
            read_bytes = len;
            work_units = 1;
        }
        break;
    case AUTOVSOC_SEC_HSM_CMD_SHA256:
        if (len == 0 || len > max_buf_) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
        } else {
            read_bytes = len;
            write_bytes = 32;
            work_units = len;
        }
        break;
    case AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256:
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
        } else if (len == 0 || len > max_buf_) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
        } else {
            read_bytes = len;
            write_bytes = 32;
            work_units = len;
        }
        break;
    case AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC:
    case AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC: {
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
        } else {
            const size_t klen = kv_.length(slot);
            if (klen != 16 && klen != 32) {
                rc = AUTOVSOC_SEC_RES_BAD_LEN;
            } else if (len == 0 || len > max_buf_) {
                rc = AUTOVSOC_SEC_RES_BAD_LEN;
            } else if (!fits_32bit(static_cast<uint64_t>(ctx.src_addr) +
                                   len) ||
                       !fits_32bit(static_cast<uint64_t>(ctx.src_addr) + len +
                                   16u) ||
                       !fits_32bit(static_cast<uint64_t>(ctx.dest_addr) +
                                   len)) {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            } else {
                read_bytes = static_cast<uint64_t>(len) + 16u;
                write_bytes = len;
                work_units = len;
            }
        }
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_AES_CMAC:
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
        } else {
            const size_t klen = kv_.length(slot);
            if (klen != 16 && klen != 32) {
                rc = AUTOVSOC_SEC_RES_BAD_LEN;
            } else if (len > max_buf_) {
                rc = AUTOVSOC_SEC_RES_BAD_LEN;
            } else {
                read_bytes = len;
                write_bytes = 16;
                work_units = len;
            }
        }
        break;
    case AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY:
        if (!ecdsa_.supported()) {
            rc = AUTOVSOC_SEC_RES_UNSUPP;
        } else if (slot >= KeyVault::kSlots || !kv_.valid(slot) ||
                   kv_.length(slot) != 64) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
        } else if (len != 96) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
        } else {
            read_bytes = 96;
            work_units = 96;
        }
        break;
    default:
        rc = AUTOVSOC_SEC_RES_BAD_CMD;
        break;
    }

    if (timed) {
        const sc_core::sc_time d = ns_delay(tp.setup_ns);
        if (d != sc_core::SC_ZERO_TIME) {
            wait(d);
        }
        if (!sched_.current(ctx.generation)) {
            return cancelled();
        }
    }

    SecureBuffer out_data;
    SecureBuffer key_data;
    const uint32_t out_addr = ctx.dest_addr;

    if (rc == AUTOVSOC_SEC_RES_OK) {
        DmaChannel dma(mem, dma_chunk_);
        auto dma_read = [&](uint32_t addr, void *dst, size_t n) -> bool {
            if (n == 0) {
                return true;
            }
            return dma.read(addr, dst, n).ok();
        };

        // Phase 2: modeled DMA-read latency before any guest read or Key
        // Vault update.
        if (timed) {
            const sc_core::sc_time d = dma_delay(read_bytes, tp);
            if (d != sc_core::SC_ZERO_TIME) {
                wait(d);
            }
            if (!sched_.current(ctx.generation)) {
                return cancelled();
            }
        }

        // Phase 3: DMA reads and functional processing into local buffers.
        switch (cmd) {
        case AUTOVSOC_SEC_HSM_CMD_LOAD_KEY:
            key_data.resize(len);
            if (dma_read(ctx.src_addr, key_data.data(), len)) {
                processing_executed = true;
            } else {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            }
            break;
        case AUTOVSOC_SEC_HSM_CMD_SHA256: {
            SecureBuffer src(len);
            out_data.resize(32);
            if (!dma_read(ctx.src_addr, src.data(), len)) {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            } else {
                processing_executed = true;
                if (!sha_.compute(src.data(), len, out_data.data())) {
                    rc = AUTOVSOC_SEC_RES_CRYPTO;
                }
            }
            break;
        }
        case AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256: {
            SecureBuffer key(KeyVault::kMaxKey);
            size_t klen = 0;
            kv_.get(slot, key.data(), &klen);
            SecureBuffer src(len);
            out_data.resize(32);
            if (!dma_read(ctx.src_addr, src.data(), len)) {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            } else {
                processing_executed = true;
                if (!hmac_.hmac(key.data(), klen, src.data(), len,
                                out_data.data())) {
                    rc = AUTOVSOC_SEC_RES_CRYPTO;
                }
            }
            break;
        }
        case AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC:
        case AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC: {
            const size_t klen = kv_.length(slot);
            SecureBuffer key(KeyVault::kMaxKey);
            kv_.get(slot, key.data(), nullptr);
            SecureBuffer iv(16);
            SecureBuffer src(len);
            out_data.resize(len);
            const uint32_t iv_addr = ctx.src_addr + len;
            if (!dma_read(ctx.src_addr, src.data(), len) ||
                !dma_read(iv_addr, iv.data(), iv.size())) {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            } else {
                processing_executed = true;
                if (!aes_.ctr(key.data(), klen, iv.data(), src.data(),
                              out_data.data(), len)) {
                    rc = AUTOVSOC_SEC_RES_CRYPTO;
                }
            }
            break;
        }
        case AUTOVSOC_SEC_HSM_CMD_AES_CMAC: {
            const size_t klen = kv_.length(slot);
            SecureBuffer key(KeyVault::kMaxKey);
            kv_.get(slot, key.data(), nullptr);
            SecureBuffer src(len ? len : 1);
            out_data.resize(16);
            if (!dma_read(ctx.src_addr, src.data(), len)) {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            } else {
                processing_executed = true;
                if (!aes_.cmac(key.data(), klen, src.data(), len,
                               out_data.data())) {
                    rc = AUTOVSOC_SEC_RES_CRYPTO;
                }
            }
            break;
        }
        case AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY: {
            SecureBuffer pub(64);
            kv_.get(slot, pub.data(), nullptr);
            SecureBuffer buf(96);
            if (!dma_read(ctx.src_addr, buf.data(), buf.size())) {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            } else {
                processing_executed = true;
                rc = ecdsa_.verify(pub.data(), buf.data(), buf.data() + 32)
                         ? AUTOVSOC_SEC_RES_OK
                         : AUTOVSOC_SEC_RES_VERIFY;
            }
            break;
        }
        default:
            break;
        }
    }

    // Phase 4: modeled processing latency whenever processing actually ran
    // (including ECDSA VERIFY failures, which are valid executed checks).
    if (timed && processing_executed) {
        const sc_core::sc_time d = stage_delay(work_units, tp);
        if (d != sc_core::SC_ZERO_TIME) {
            wait(d);
        }
        if (!sched_.current(ctx.generation)) {
            return cancelled();
        }
    }

    // Phase 5: modeled DMA-write latency before output/vault commit only for
    // commands that actually have an output transaction / Key Vault write.
    if (rc == AUTOVSOC_SEC_RES_OK) {
        if (timed) {
            const sc_core::sc_time d = dma_delay(write_bytes, tp);
            if (d != sc_core::SC_ZERO_TIME) {
                wait(d);
            }
            if (!sched_.current(ctx.generation)) {
                return cancelled();
            }
        }
        if (cmd == AUTOVSOC_SEC_HSM_CMD_LOAD_KEY) {
            if (timed) {
                const sc_core::sc_time d = ns_delay(tp.key_vault_write_ns);
                if (d != sc_core::SC_ZERO_TIME) {
                    wait(d);
                }
                if (!sched_.current(ctx.generation)) {
                    return cancelled();
                }
            }
            if (!kv_.load(slot, key_data.data(), len)) {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            }
        } else if (!out_data.empty()) {
            DmaChannel dma(mem, dma_chunk_);
            if (!dma.write(out_addr, out_data.data(), out_data.size()).ok()) {
                rc = AUTOVSOC_SEC_RES_CRYPTO;
            }
        }
    }

    if (timed) {
        const sc_core::sc_time d = ns_delay(tp.completion_ns);
        if (d != sc_core::SC_ZERO_TIME) {
            wait(d);
        }
        if (!sched_.current(ctx.generation)) {
            return cancelled();
        }
    }
    return ExecResult{rc, false};
}

void HsmModule::publish(const SipJobContext &ctx, uint32_t rc,
                        sc_core::sc_time t0)
{
    bank_.status &= ~1u;
    bank_.result_status = rc;
    irq_.latch(rc == AUTOVSOC_SEC_RES_OK
                   ? (1u << SipRegisterBank::kIrqDone)
                   : (1u << SipRegisterBank::kIrqErr));
    sched_.complete(rc == AUTOVSOC_SEC_RES_OK ? IpJobState::Done
                                               : IpJobState::Error);
    last_error_ = rc;
    last_job_time_ = sc_core::sc_time_stamp() - t0;
    trace(rc == AUTOVSOC_SEC_RES_OK ? TraceEvent::JobDone
                                    : TraceEvent::JobError,
          ctx.generation, ctx.cmd, ctx.src_addr, 0, rc);
    if (on_irq_change) {
        on_irq_change();
    }
}

void HsmModule::run_command(uint32_t cmd)
{
    start_command(cmd);
}

void HsmModule::start_command(uint32_t cmd)
{
    if (sched_.busy()) {
        trace(TraceEvent::JobRejectedBusy, sched_.generation(), cmd);
        return;
    }
    SipJobContext ctx;
    ctx.cmd = cmd;
    ctx.src_addr = bank_.source_addr;
    ctx.dest_addr = bank_.dest_addr;
    ctx.length = bank_.length;
    ctx.key_slot = bank_.key_slot;
    ctx.algorithm = bank_.algorithm;
    if (!sched_.accept(ctx)) {
        trace(TraceEvent::JobRejectedBusy, sched_.generation(), cmd);
        return;
    }
    bank_.command = cmd;
    bank_.status |= 1u;
    trace(TraceEvent::JobAccepted, ctx.generation, cmd, ctx.src_addr);

    if (profile_ == SimProfile::Functional) {
        sc_core::sc_time t0 = sc_core::sc_time_stamp();
        ExecResult r = execute(ctx, false);
        if (!r.cancelled && sched_.current(ctx.generation)) {
            publish(ctx, r.rc, t0);
        }
    } else {
        ev_.notify(sc_core::SC_ZERO_TIME);
    }
}

void HsmModule::command_worker()
{
    for (;;) {
        wait(ev_);
        SipJobContext ctx;
        if (!sched_.take_pending(ctx)) {
            continue;
        }
        if (!sched_.current(ctx.generation)) {
            continue;
        }
        sc_core::sc_time t0 = sc_core::sc_time_stamp();
        ExecResult r = execute(ctx, true);
        if (r.cancelled) {
            continue;
        }
        if (!sched_.current(ctx.generation)) {
            continue;
        }
        publish(ctx, r.rc, t0);
    }
}

} // namespace autovsoc
