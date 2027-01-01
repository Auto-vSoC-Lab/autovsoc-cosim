#include "ips/system/scp_subsystem.h"

namespace autovsoc {

ScpSubsystem::ScpSubsystem(Mhu *mhu, PowerController *power,
                           ClockController *clock, PllModel *pll,
                           GlobalTimestamp *timestamp, SafetyMonitor *monitor)
    : mhu_(mhu),
      power_(power),
      clock_(clock),
      pll_(pll),
      timestamp_(timestamp),
      monitor_(monitor)
{
}

bool ScpSubsystem::configure_sram(uint32_t bytes, std::string *err)
{
    if (bytes == 0 || bytes > ScpSram::kDefaultBytes) {
        if (err) *err = "invalid SCP SRAM size";
        return false;
    }
    sram_ = ScpSram(bytes);
    return true;
}

bool ScpSubsystem::transaction_allowed(std::string *err) const
{
    if (clock_ && !clock_->admit("scp_clk", err)) {
        return false;
    }
    if (power_) {
        return power_->admit("VDD_SCP", err);
    }
    return true;
}

bool ScpSubsystem::boot(std::string *err)
{
    if (!transaction_allowed(err)) {
        return false;
    }
    if (pll_ && pll_->state() != PllState::Locked) {
        if (err) *err = "SCP_PLL_NOT_LOCKED";
        return false;
    }
    if (mhu_) {
        mhu_->configure_endpoint("SCP");
    }
    booted_ = true;
    return true;
}

bool ScpSubsystem::power_down(std::string *err)
{
    if (!power_) {
        if (err) *err = "no power controller";
        return false;
    }
    if (!power_->request_state("VDD_SCP", PowerState::Off, err)) {
        return false;
    }
    booted_ = false;
    return true;
}

bool ScpSubsystem::wake(std::string *err)
{
    if (!power_) {
        if (err) *err = "no power controller";
        return false;
    }
    return power_->trigger_wakeup("VDD_SCP", err);
}

bool ScpSubsystem::reset(std::string *err)
{
    (void)err;
    sram_.reset();
    pvt_.reset();
    booted_ = false;
    if (mhu_) {
        mhu_->reset_endpoint("SCP");
    }
    return true;
}

bool ScpSubsystem::send_mhu(const std::string &to, uint32_t channel,
                            uint32_t payload, std::string *err)
{
    if (!transaction_allowed(err)) {
        return false;
    }
    if (!mhu_) {
        if (err) *err = "no MHU";
        return false;
    }
    return mhu_->send("SCP", to, channel, payload, err);
}

bool ScpSubsystem::receive_mhu(const std::string &from, uint32_t channel,
                               uint32_t *payload, std::string *err)
{
    if (!transaction_allowed(err)) {
        return false;
    }
    if (!mhu_) {
        if (err) *err = "no MHU";
        return false;
    }
    return mhu_->receive(from, "SCP", channel, payload, err);
}

bool ScpSubsystem::read_rtc(uint64_t *ns) const
{
    if (!ns || !timestamp_) {
        return false;
    }
    *ns = timestamp_->capture();
    return true;
}

bool ScpSubsystem::pll_locked() const
{
    return pll_ && pll_->state() == PllState::Locked;
}

bool ScpSubsystem::powered() const
{
    return !power_ || power_->state("VDD_SCP") == PowerState::On;
}

} // namespace autovsoc
