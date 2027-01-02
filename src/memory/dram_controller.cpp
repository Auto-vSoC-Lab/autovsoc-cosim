#include "memory/dram_controller.h"

#include <cmath>

namespace autovsoc {

namespace {
// Reduced mapping uses fixed bit fields: bank [13:12], channel [15:14], row [31:16].
bool is_supported_count(uint32_t v)
{
    return v == 1 || v == 2 || v == 4;
}
} // namespace

DramController::DramController(MemoryTarget *backend, uint64_t base,
                               uint64_t size,
                               const DramTimingConfig &timing)
    : backend_(backend), base_(base), size_(size), timing_(timing)
{
    if (size == 0 || base > UINT64_MAX - size ||
        timing_.controller_count != 1 ||
        !is_supported_count(timing_.channels) ||
        !is_supported_count(timing_.banks_per_channel) ||
        timing_.bus_width_bits == 0 || timing_.queue_depth == 0 ||
        timing_.bandwidth_bytes_per_second <= 0.0) {
        valid_ = false;
    }
}

void DramController::reset()
{
    banks_.clear();
    stats_ = DramStats{};
}

uint32_t DramController::bank_index(uint64_t address) const
{
    const uint64_t off = address - base_;
    const uint64_t bank_mask = timing_.banks_per_channel - 1;
    const uint64_t channel_mask = timing_.channels - 1;
    const uint32_t bank = static_cast<uint32_t>((off >> 12) & bank_mask);
    const uint32_t channel = static_cast<uint32_t>((off >> 14) & channel_mask);
    return channel * timing_.banks_per_channel + bank;
}

uint64_t DramController::row_index(uint64_t address) const
{
    const uint64_t off = address - base_;
    return off >> 16;
}

MemoryResult DramController::read(const MemoryRequest &request)
{
    return transfer(request, false);
}

MemoryResult DramController::write(const MemoryRequest &request)
{
    return transfer(request, true);
}

MemoryResult DramController::transfer(const MemoryRequest &request,
                                      bool is_write)
{
    MemoryResult result;
    if (!valid_) {
        result.error = MemoryError::AddressError;
        return result;
    }
    if (request.length == 0) {
        return result;
    }
    if (request.data == nullptr) {
        result.error = MemoryError::NullBuffer;
        return result;
    }
    if (backend_ == nullptr) {
        result.error = MemoryError::BackendError;
        return result;
    }
    if (!memory_range_within(request.address, request.length, base_, size_)) {
        result.error = MemoryError::AddressError;
        return result;
    }

    const uint32_t bank = bank_index(request.address);
    const uint64_t row = row_index(request.address);
    BankState &bs = banks_[bank];
    double service = 0.0;
    if (!bs.row_open) {
        service += timing_.activate_ns;
        stats_.row_misses++;
    } else if (bs.open_row != row) {
        service += timing_.precharge_ns + timing_.activate_ns;
        stats_.row_conflicts++;
    } else {
        stats_.row_hits++;
    }
    if (bs.row_open && bs.open_row == row &&
        bs.last_op != LastOp::None &&
        bs.last_op != (is_write ? LastOp::Write : LastOp::Read)) {
        service += is_write ? timing_.write_recovery_ns : 0.0;
    }
    service += is_write ? timing_.write_cmd_ns : timing_.read_cmd_ns;
    service += std::ceil(static_cast<double>(request.length) * 1e9 /
                         timing_.bandwidth_bytes_per_second);
    if (service < timing_.row_active_min_ns) {
        service = timing_.row_active_min_ns;
    }

    bs.row_open = true;
    bs.open_row = row;
    bs.last_op = is_write ? LastOp::Write : LastOp::Read;

    MemoryRequest inner = request;
    result = is_write ? backend_->write(inner) : backend_->read(inner);
    result.service_time_ns = service;
    stats_.requests++;
    stats_.service_time_ns_total += static_cast<uint64_t>(service);
    if (is_write) {
        stats_.write_bytes += result.bytes_completed;
    } else {
        stats_.read_bytes += result.bytes_completed;
    }
    return result;
}

} // namespace autovsoc
