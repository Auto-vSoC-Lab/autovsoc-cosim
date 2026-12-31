#include "infrastructure/control_client.h"

namespace autovsoc {

const char *ControlClient::action_name(ControlAction action)
{
    switch (action) {
    case ControlAction::ResetAssert: return "RESET_ASSERT";
    case ControlAction::ResetRelease: return "RESET_RELEASE";
    case ControlAction::Halt: return "HALT";
    case ControlAction::Stop: return "STOP";
    case ControlAction::DebugSnapshot: return "DEBUG_SNAPSHOT";
    }
    return "UNKNOWN";
}

ControlResponse ControlClient::request(uint16_t domain_id,
                                       ControlAction action,
                                       uint64_t request_id) const
{
    (void)request_id;
    ControlResponse r;
    if (!qwp3_passed_) {
        r.status = ControlStatus::Unsupported;
        r.message = "QWP-3 control endpoint not passed; legacy dev 90 reset is available";
        return r;
    }
    if (domain_id == 0 || domain_id > 4) {
        r.status = ControlStatus::Error;
        r.message = "unknown CPU domain";
        return r;
    }
    r.status = ControlStatus::Ok;
    r.message = std::string(action_name(action)) +
                " queued for execution-state control";
    return r;
}

} // namespace autovsoc
