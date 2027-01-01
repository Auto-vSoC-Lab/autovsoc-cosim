#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace autovsoc {

struct I2cTransaction {
    uint8_t address = 0;
    bool read = false;
    uint8_t reg = 0;
    std::vector<uint8_t> data;
};

// Reduced I2C bus controller (Phase 10, hardware-local/test-only): 1-2 buses,
// attachable targets, explicit ACK/NACK and timeout injection.
class I2cController {
public:
    explicit I2cController(uint32_t bus = 0);

    uint32_t bus() const { return bus_; }
    bool attach_device(uint8_t address,
                       std::function<bool(I2cTransaction &)> fn,
                       std::string *err = nullptr);
    void detach_all();
    void set_force_timeout(bool force) { force_timeout_ = force; }
    bool transfer(I2cTransaction &tx, std::string *err = nullptr);
    uint32_t transfers() const { return transfers_; }
    uint32_t nacks() const { return nacks_; }
    uint32_t timeouts() const { return timeouts_; }
    void reset();

private:
    uint32_t bus_;
    bool force_timeout_ = false;
    std::map<uint8_t, std::function<bool(I2cTransaction &)>> devices_;
    uint32_t transfers_ = 0;
    uint32_t nacks_ = 0;
    uint32_t timeouts_ = 0;
};

} // namespace autovsoc
