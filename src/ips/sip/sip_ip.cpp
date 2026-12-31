#include "ips/sip/sip_ip.h"

#include "ips/sip/engines/crypto_engine.h"
#include <openssl/crypto.h>
#include <cstring>
#include <vector>

namespace autovsoc {

namespace {
const TimingParams &zero_timing()
{
    static const TimingParams kZero;
    return kZero;
}

struct CleanseGuard {
    void *ptr;
    size_t len;
    ~CleanseGuard()
    {
        if (ptr && len) {
            OPENSSL_cleanse(ptr, len);
        }
    }
};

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
    uint8_t key[KeyVault::kMaxKey];
    CleanseGuard key_guard{key, sizeof(key)};
    size_t klen = 0;
    if (!kv_.get(slot, key, &klen)) {
        return false;
    }
    return CryptoEngine::hmac_sha256(key, klen, msg, len, out);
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
    std::vector<uint8_t> out_data;
    const uint32_t out_addr = ctx.dest_addr;

    auto cancelled = [&]() { return ExecResult{0, true}; };

    if (timed) {
        const sc_core::sc_time d = ns_delay(tp.setup_ns);
        if (d != sc_core::SC_ZERO_TIME) {
            wait(d);
        }
        if (!sched_.current(ctx.generation)) {
            return cancelled();
        }
    }

    // DMA delay is modeled once by the IP timing model (DmaChannel is
    // constructed without a timing pointer).
    DmaChannel dma(mem, dma_chunk_);
    auto read_ok = [&](uint32_t addr, void *dst, size_t n) -> bool {
        if (n == 0) {
            return true;
        }
        DmaResult r = dma.read(addr, dst, n);
        if (r.ok()) {
            read_bytes += n;
        }
        return r.ok();
    };

    uint8_t key[KeyVault::kMaxKey];
    CleanseGuard key_guard{key, sizeof(key)};

    switch (cmd) {
    case AUTOVSOC_SEC_HSM_CMD_LOAD_KEY: {
        if (slot >= KeyVault::kSlots) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        if (len == 0 || len > KeyVault::kMaxKey) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        std::vector<uint8_t> k(len);
        bool ok = read_ok(ctx.src_addr, k.data(), len) &&
                  kv_.load(slot, k.data(), len);
        OPENSSL_cleanse(k.data(), k.size());
        rc = ok ? AUTOVSOC_SEC_RES_OK : AUTOVSOC_SEC_RES_CRYPTO;
        work_units = 1;
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_SHA256: {
        if (len == 0 || len > max_buf_) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        std::vector<uint8_t> src(len);
        out_data.resize(32);
        bool ok = read_ok(ctx.src_addr, src.data(), len) &&
                  sha_.compute(src.data(), len, out_data.data());
        rc = ok ? AUTOVSOC_SEC_RES_OK : AUTOVSOC_SEC_RES_CRYPTO;
        work_units = len;
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256: {
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        if (len == 0 || len > max_buf_) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        size_t klen = 0;
        kv_.get(slot, key, &klen);
        std::vector<uint8_t> src(len);
        out_data.resize(32);
        bool ok = read_ok(ctx.src_addr, src.data(), len) &&
                  hmac_.hmac(key, klen, src.data(), len, out_data.data());
        rc = ok ? AUTOVSOC_SEC_RES_OK : AUTOVSOC_SEC_RES_CRYPTO;
        work_units = len;
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC:
    case AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC: {
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        const size_t klen = kv_.length(slot);
        if (klen != 16 && klen != 32) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        if (len == 0 || len > max_buf_) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        if (!fits_32bit(static_cast<uint64_t>(ctx.src_addr) + len) ||
            !fits_32bit(static_cast<uint64_t>(ctx.src_addr) + len + 16u) ||
            !fits_32bit(static_cast<uint64_t>(ctx.dest_addr) + len)) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
            break;
        }
        kv_.get(slot, key, nullptr);
        uint8_t iv[16];
        CleanseGuard iv_guard{iv, sizeof(iv)};
        std::vector<uint8_t> src(len);
        out_data.resize(len);
        const uint32_t iv_addr = ctx.src_addr + len;
        bool ok = read_ok(ctx.src_addr, src.data(), len) &&
                  read_ok(iv_addr, iv, sizeof(iv)) &&
                  aes_.ctr(key, klen, iv, src.data(), out_data.data(), len);
        rc = ok ? AUTOVSOC_SEC_RES_OK : AUTOVSOC_SEC_RES_CRYPTO;
        work_units = len;
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_AES_CMAC: {
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        const size_t klen = kv_.length(slot);
        if (klen != 16 && klen != 32) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        if (len > max_buf_) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        kv_.get(slot, key, nullptr);
        std::vector<uint8_t> src(len ? len : 1);
        out_data.resize(16);
        bool ok = read_ok(ctx.src_addr, src.data(), len) &&
                  aes_.cmac(key, klen, src.data(), len, out_data.data());
        rc = ok ? AUTOVSOC_SEC_RES_OK : AUTOVSOC_SEC_RES_CRYPTO;
        work_units = len;
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY: {
        if (!ecdsa_.supported()) {
            rc = AUTOVSOC_SEC_RES_UNSUPP;
            break;
        }
        if (slot >= KeyVault::kSlots || !kv_.valid(slot) ||
            kv_.length(slot) != 64) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        if (len != 96) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        uint8_t pub[64];
        uint8_t buf[96];
        kv_.get(slot, pub, nullptr);
        if (!read_ok(ctx.src_addr, buf, sizeof(buf))) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
            break;
        }
        rc = ecdsa_.verify(pub, buf, buf + 32) ? AUTOVSOC_SEC_RES_OK
                                                : AUTOVSOC_SEC_RES_VERIFY;
        work_units = 96;
        break;
    }
    default:
        rc = AUTOVSOC_SEC_RES_BAD_CMD;
        break;
    }

    if (rc != AUTOVSOC_SEC_RES_OK) {
        out_data.clear();
    }
    if (!out_data.empty()) {
        write_bytes = out_data.size();
    }

    // Timed profile: finish modeled read/processing/DMA-write latency before
    // committing output bytes to guest memory. A reset during any modeled
    // wait cancels the job without committing pending output.
    if (timed) {
        const sc_core::sc_time stages[] = {
            dma_delay(read_bytes, tp),
            stage_delay(work_units, tp),
            dma_delay(write_bytes, tp),
        };
        for (const sc_core::sc_time &d : stages) {
            if (d != sc_core::SC_ZERO_TIME) {
                wait(d);
            }
            if (!sched_.current(ctx.generation)) {
                return cancelled();
            }
        }
    }

    if (rc == AUTOVSOC_SEC_RES_OK && !out_data.empty()) {
        DmaResult wr = dma.write(out_addr, out_data.data(), out_data.size());
        if (!wr.ok()) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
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
