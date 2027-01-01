#include "ips/video/deserializer.h"

namespace autovsoc {

Deserializer::Deserializer(uint32_t inputs)
    : inputs_(inputs ? inputs : 2)
{
    if (inputs_ > kMaxInputs) {
        inputs_ = kMaxInputs;
    }
    states_.assign(inputs_, LinkState::Unlinked);
}

bool Deserializer::configure_inputs(uint32_t inputs)
{
    if (inputs == 0 || inputs > kMaxInputs) {
        return false;
    }
    inputs_ = inputs;
    states_.assign(inputs_, LinkState::Unlinked);
    return true;
}

bool Deserializer::lock(uint32_t input)
{
    if (input >= inputs_) {
        return false;
    }
    states_[input] = LinkState::Locked;
    return true;
}

bool Deserializer::link_lost(uint32_t input)
{
    if (input >= inputs_) {
        return false;
    }
    states_[input] = LinkState::LinkLost;
    link_loss_count_++;
    return true;
}

bool Deserializer::link_reinit(uint32_t input)
{
    if (input >= inputs_) {
        return false;
    }
    states_[input] = LinkState::Locked;
    return true;
}

LinkState Deserializer::state(uint32_t input) const
{
    if (input >= states_.size()) {
        return LinkState::Unlinked;
    }
    return states_[input];
}

bool Deserializer::transmit(uint32_t input,
                            const DeserializerFrame &frame) const
{
    if (input >= inputs_ || states_[input] != LinkState::Locked) {
        return false;
    }
    if (frame.width == 0 || frame.height == 0 || frame.row_bytes == 0) {
        return false;
    }
    if (frame.payload.size() !=
        static_cast<size_t>(frame.row_bytes) * frame.height) {
        return false;
    }
    return true;
}

void Deserializer::reset()
{
    for (LinkState &s : states_) {
        s = LinkState::Unlinked;
    }
    link_loss_count_ = 0;
}

} // namespace autovsoc
