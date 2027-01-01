#include "infrastructure/pll_model.h"

namespace autovsoc {

PllModel::PllModel(double lock_delay_ns, double target_freq_mhz)
    : lock_delay_ns_(lock_delay_ns > 0.0 ? lock_delay_ns : 1000.0),
      target_freq_mhz_(target_freq_mhz > 0.0 ? target_freq_mhz : 1000.0)
{
}

void PllModel::set_lock_delay_ns(double ns)
{
    if (ns > 0.0) {
        lock_delay_ns_ = ns;
    }
}

void PllModel::set_target_freq_mhz(double mhz)
{
    if (mhz <= 0.0) {
        return;
    }
    const bool changed = mhz != target_freq_mhz_;
    target_freq_mhz_ = mhz;
    if (changed && state_ == PllState::Locked) {
        state_ = PllState::Locking;
        elapsed_ns_ = 0.0;
    }
}

bool PllModel::start()
{
    if (state_ == PllState::Fault) {
        return false;
    }
    if (state_ == PllState::Locked || state_ == PllState::Locking) {
        return true;
    }
    state_ = PllState::Locking;
    elapsed_ns_ = 0.0;
    return true;
}

void PllModel::power_off()
{
    state_ = PllState::Off;
    elapsed_ns_ = 0.0;
}

void PllModel::advance_ns(double dt)
{
    if (dt <= 0.0 || state_ != PllState::Locking) {
        return;
    }
    elapsed_ns_ += dt;
    if (elapsed_ns_ >= lock_delay_ns_) {
        elapsed_ns_ = lock_delay_ns_;
        state_ = PllState::Locked;
    }
}

void PllModel::force_fault()
{
    state_ = PllState::Fault;
    elapsed_ns_ = 0.0;
}

void PllModel::clear_fault()
{
    if (state_ == PllState::Fault) {
        state_ = PllState::Off;
        elapsed_ns_ = 0.0;
    }
}

void PllModel::reset()
{
    state_ = PllState::Off;
    elapsed_ns_ = 0.0;
}

double PllModel::current_freq_mhz() const
{
    return state_ == PllState::Locked ? target_freq_mhz_ : 0.0;
}

} // namespace autovsoc
