#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace autovsoc {

// Reduced Message Handling Unit (Phase 7 single owner): up to 4 channels in
// each direction between domain endpoints (APP/SCP/SEC/SAIL), doorbell/status/
// ack/IRQ/overflow/backpressure and per-domain reset isolation.
class Mhu {
public:
    static constexpr uint32_t kChannels = 4;

    Mhu();

    bool configure_endpoint(const std::string &domain,
                            std::string *err = nullptr);
    bool has_endpoint(const std::string &domain) const;
    bool reset_endpoint(const std::string &domain);

    bool send(const std::string &from, const std::string &to,
              uint32_t channel, uint32_t payload,
              std::string *err = nullptr);
    bool receive(const std::string &from, const std::string &to,
                 uint32_t channel, uint32_t *payload,
                 std::string *err = nullptr);
    bool ack(const std::string &from, const std::string &to,
             uint32_t channel, std::string *err = nullptr);

    bool irq_pending(const std::string &domain) const;
    uint32_t irq_status(const std::string &domain) const;
    void clear_irq(const std::string &domain, uint32_t bits = 0xffffffffu);
    uint32_t overflow_count(const std::string &from, const std::string &to) const;
    uint32_t messages_sent(const std::string &from,
                           const std::string &to) const;
    bool channel_busy(const std::string &from, const std::string &to,
                      uint32_t channel) const;

    void reset();

private:
    struct Slot {
        bool valid = false;
        uint32_t payload = 0;
        bool doorbell = false;
    };
    using Key = std::pair<std::string, std::string>;
    std::map<Key, std::vector<Slot>> channels_; // indexed [from,to][0..3]
    std::map<Key, uint32_t> overflow_;
    std::map<Key, uint32_t> sent_;
    std::map<std::string, uint32_t> irq_status_;
    std::map<std::string, bool> endpoints_;
};

} // namespace autovsoc
