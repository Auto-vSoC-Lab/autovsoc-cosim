#pragma once

#include <cstdint>
#include <string>

namespace autovsoc {

enum class ControlAction { ResetAssert, ResetRelease, Halt, Stop, DebugSnapshot };
enum class ControlStatus { Ok, Unsupported, Error };

struct ControlResponse {
    ControlStatus status = ControlStatus::Unsupported;
    std::string message;
};

// SystemC-side execution/reset control client. Power-domain state is owned by
// PowerDomainRegistry, not by this client; there is no POWER_STATE_REQUEST to
// QEMU. Until QWP-3 passes all actions return explicit UNSUPPORTED.
class ControlClient {
public:
    void set_qwp3_passed(bool passed)
    {
        qwp3_passed_ = passed;
    }
    bool qwp3_passed() const
    {
        return qwp3_passed_;
    }
    ControlResponse request(uint16_t domain_id, ControlAction action,
                            uint64_t request_id) const;
    static const char *action_name(ControlAction action);

private:
    bool qwp3_passed_ = false;
};

} // namespace autovsoc
