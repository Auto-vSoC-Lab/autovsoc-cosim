#include "ips/peripheral/spi.h"

namespace autovsoc {

SpiController::SpiController() = default;

bool SpiController::configure(uint32_t line_count, std::string *err)
{
    if (line_count != 1 && line_count != 2 && line_count != 4 &&
        line_count != 8) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    lines_ = line_count;
    return true;
}

bool SpiController::transfer(const std::vector<uint8_t> &tx,
                             std::vector<uint8_t> &rx, std::string *err)
{
    if (tx.empty() || tx.size() > kMaxFrameBytes) {
        if (err) *err = "BAD_FRAME";
        return false;
    }
    if (!device_) {
        if (err) *err = "NO_DEVICE";
        return false;
    }
    rx.clear();
    if (!device_(tx, rx)) {
        if (err) *err = "SPI_ERROR";
        return false;
    }
    frames_++;
    return true;
}

void SpiController::reset()
{
    lines_ = 1;
    frames_ = 0;
}

} // namespace autovsoc
