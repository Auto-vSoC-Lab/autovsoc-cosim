#include "ips/peripheral/i2c.h"

namespace autovsoc {

I2cController::I2cController(uint32_t bus) : bus_(bus)
{
}

bool I2cController::attach_device(uint8_t address,
                                  std::function<bool(I2cTransaction &)> fn,
                                  std::string *err)
{
    if (!fn || address == 0 || address > 0x7f || devices_.count(address)) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    devices_[address] = std::move(fn);
    return true;
}

void I2cController::detach_all()
{
    devices_.clear();
}

bool I2cController::transfer(I2cTransaction &tx, std::string *err)
{
    transfers_++;
    if (force_timeout_) {
        timeouts_++;
        if (err) *err = "I2C_TIMEOUT";
        return false;
    }
    auto it = devices_.find(tx.address);
    if (it == devices_.end() || !it->second(tx)) {
        nacks_++;
        if (err) *err = "I2C_NACK";
        return false;
    }
    return true;
}

void I2cController::reset()
{
    force_timeout_ = false;
    transfers_ = nacks_ = timeouts_ = 0;
}

} // namespace autovsoc
