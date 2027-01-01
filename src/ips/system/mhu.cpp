#include "ips/system/mhu.h"

#include <algorithm>

namespace autovsoc {

Mhu::Mhu()
{
    static const char *domains[] = {"APP", "SCP", "SEC", "SAIL"};
    for (const char *d : domains) {
        endpoints_[d] = true;
        irq_status_[d] = 0;
    }
}

bool Mhu::configure_endpoint(const std::string &domain, std::string *err)
{
    if (domain.empty()) {
        if (err) {
            *err = "empty MHU domain";
        }
        return false;
    }
    endpoints_[domain] = true;
    irq_status_[domain] = 0;
    return true;
}

bool Mhu::has_endpoint(const std::string &domain) const
{
    auto it = endpoints_.find(domain);
    return it != endpoints_.end() && it->second;
}

bool Mhu::reset_endpoint(const std::string &domain)
{
    if (!has_endpoint(domain)) {
        return false;
    }
    // Clear channels and IRQ state involving only this endpoint; other domains
    // and their channels remain isolated.
    for (auto it = channels_.begin(); it != channels_.end();) {
        if (it->first.first == domain || it->first.second == domain) {
            it = channels_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = overflow_.begin(); it != overflow_.end();) {
        if (it->first.first == domain || it->first.second == domain) {
            it = overflow_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = sent_.begin(); it != sent_.end();) {
        if (it->first.first == domain || it->first.second == domain) {
            it = sent_.erase(it);
        } else {
            ++it;
        }
    }
    irq_status_[domain] = 0;
    return true;
}

bool Mhu::send(const std::string &from, const std::string &to,
               uint32_t channel, uint32_t payload, std::string *err)
{
    if (channel >= kChannels || !has_endpoint(from) || !has_endpoint(to) ||
        from == to) {
        if (err) {
            *err = "invalid MHU endpoint/channel";
        }
        return false;
    }
    auto &slots = channels_[{from, to}];
    if (slots.size() < kChannels) {
        slots.resize(kChannels);
    }
    if (slots[channel].valid) {
        overflow_[{from, to}]++;
        if (err) {
            *err = "MHU_BACKPRESSURE";
        }
        return false;
    }
    slots[channel].valid = true;
    slots[channel].payload = payload;
    slots[channel].doorbell = true;
    sent_[{from, to}]++;
    irq_status_[to] |= (1u << channel);
    return true;
}

bool Mhu::receive(const std::string &from, const std::string &to,
                  uint32_t channel, uint32_t *payload, std::string *err)
{
    if (channel >= kChannels || !has_endpoint(from) || !has_endpoint(to)) {
        if (err) {
            *err = "invalid MHU endpoint/channel";
        }
        return false;
    }
    auto it = channels_.find({from, to});
    if (it == channels_.end() || channel >= it->second.size() ||
        !it->second[channel].valid) {
        if (err) {
            *err = "MHU_EMPTY";
        }
        return false;
    }
    Slot &s = it->second[channel];
    if (payload) {
        *payload = s.payload;
    }
    s.valid = false;
    s.doorbell = false;
    return true;
}

bool Mhu::ack(const std::string &from, const std::string &to,
              uint32_t channel, std::string *err)
{
    if (channel >= kChannels || !has_endpoint(from) || !has_endpoint(to)) {
        if (err) {
            *err = "invalid MHU endpoint/channel";
        }
        return false;
    }
    irq_status_[to] &= ~(1u << channel);
    return true;
}

bool Mhu::irq_pending(const std::string &domain) const
{
    auto it = irq_status_.find(domain);
    return it != irq_status_.end() && it->second != 0;
}

uint32_t Mhu::irq_status(const std::string &domain) const
{
    auto it = irq_status_.find(domain);
    return it == irq_status_.end() ? 0 : it->second;
}

void Mhu::clear_irq(const std::string &domain, uint32_t bits)
{
    auto it = irq_status_.find(domain);
    if (it != irq_status_.end()) {
        it->second &= ~bits;
    }
}

uint32_t Mhu::overflow_count(const std::string &from,
                             const std::string &to) const
{
    auto it = overflow_.find({from, to});
    return it == overflow_.end() ? 0 : it->second;
}

uint32_t Mhu::messages_sent(const std::string &from,
                            const std::string &to) const
{
    auto it = sent_.find({from, to});
    return it == sent_.end() ? 0 : it->second;
}

bool Mhu::channel_busy(const std::string &from, const std::string &to,
                       uint32_t channel) const
{
    auto it = channels_.find({from, to});
    return it != channels_.end() && channel < it->second.size() &&
           it->second[channel].valid;
}

void Mhu::reset()
{
    channels_.clear();
    overflow_.clear();
    sent_.clear();
    for (auto &kv : irq_status_) {
        kv.second = 0;
    }
}

} // namespace autovsoc
