#include "infrastructure/irq_router.h"

namespace autovsoc {

IrqRouter::IrqRouter()
{
    static const char *legacy_names[8] = {
        "HSM_DONE", "HSM_ERR", "HSM_ALERT", "TRNG",
        "SECDEBUG", "BOOTCTRL", "ISP", "LDC",
    };
    for (uint32_t i = 0; i < 8; i++) {
        IrqSource s;
        s.source_id = i;
        s.name = legacy_names[i];
        s.target_domain = (i <= 2) ? "security" : "app";
        s.vector = i;
        add_source(s);
    }
}

bool IrqRouter::add_source(const IrqSource &source, std::string *err)
{
    if (source.name.empty()) {
        if (err) {
            *err = "IRQ source name must be non-empty";
        }
        return false;
    }
    for (const IrqSource &s : sources_) {
        if (s.source_id == source.source_id) {
            if (err) {
                *err = "duplicate IRQ source id " +
                       std::to_string(source.source_id);
            }
            return false;
        }
        if (s.name == source.name) {
            if (err) {
                *err = "duplicate IRQ source name " + source.name;
            }
            return false;
        }
        if (s.target_domain == source.target_domain &&
            s.vector == source.vector) {
            if (err) {
                *err = "duplicate IRQ target/vector " + source.target_domain +
                       "/" + std::to_string(source.vector);
            }
            return false;
        }
    }
    sources_.push_back(source);
    states_[source.source_id] = IrqSourceState{};
    return true;
}

const IrqSource *IrqRouter::find(uint32_t source_id) const
{
    for (const IrqSource &s : sources_) {
        if (s.source_id == source_id) {
            return &s;
        }
    }
    return nullptr;
}

bool IrqRouter::set_input(uint32_t source_id, bool high)
{
    const IrqSource *src = find(source_id);
    if (!src) {
        return false;
    }
    IrqSourceState &st = states_[source_id];
    st.prev_input = st.input;
    st.input = high;
    if (src->level) {
        if (high) {
            if (src->latch) {
                st.status = true;
            }
            st.line = src->latch ? st.status : true;
        } else {
            st.line = src->latch ? st.status : false;
        }
    } else {
        const bool rising = high && !st.prev_input;
        if (rising && src->latch) {
            st.status = true;
        }
        st.line = src->latch ? st.status : rising;
    }
    return true;
}

bool IrqRouter::irq_line(uint32_t source_id) const
{
    auto it = states_.find(source_id);
    return it != states_.end() && it->second.line;
}

bool IrqRouter::status(uint32_t source_id) const
{
    auto it = states_.find(source_id);
    return it != states_.end() && it->second.status;
}

bool IrqRouter::clear_w1c(uint32_t source_id)
{
    const IrqSource *src = find(source_id);
    if (!src || !src->w1c) {
        return false;
    }
    IrqSourceState &st = states_[source_id];
    st.status = false;
    st.line = src->level ? (src->latch ? false : st.input) : false;
    return true;
}

const IrqSourceState *IrqRouter::state(uint32_t source_id) const
{
    auto it = states_.find(source_id);
    return it == states_.end() ? nullptr : &it->second;
}

} // namespace autovsoc
