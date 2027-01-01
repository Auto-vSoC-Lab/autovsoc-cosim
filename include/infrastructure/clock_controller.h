#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "common/dma_channel.h"
#include "common/soc_types.h"
#include "infrastructure/pll_model.h"

namespace autovsoc {

enum class ClockState { Off, On, ChangePending };

// 9-domain SystemC clock controller (Phase 7 single owner). Clock changes only
// at an idle/safe boundary; clock-off blocks/defers new work explicitly.
class ClockController {
public:
    static constexpr uint32_t kDomainCount = 9;

    ClockController();

    bool configure_domain(const std::string &name, double period_ns,
                          std::string *err = nullptr);
    bool exists(const std::string &name) const;
    int index(const std::string &name) const { return index_of(name); }
    const std::string &domain_at(uint32_t i) const { return names_.at(i); }

    bool set_enabled(const std::string &name, bool enabled,
                     std::string *err = nullptr);
    bool request_frequency(const std::string &name, double period_ns,
                           std::string *err = nullptr);
    void set_idle(const std::string &name, bool idle);
    bool is_idle(const std::string &name) const;

    ClockState state(const std::string &name) const;
    bool is_enabled(const std::string &name) const;
    double period_ns(const std::string &name) const;
    bool admit(const std::string &name, std::string *err = nullptr) const;

    void attach_pll(PllModel *pll) { pll_ = pll; }
    bool bind_ip(const std::string &ip, const std::string &domain,
                 std::string *err = nullptr);
    bool admit_ip(const std::string &ip, std::string *err = nullptr) const;
    bool bind_master(uint16_t master_id, const std::string &domain,
                     std::string *err = nullptr);
    DmaError admit_dma(const struct DmaRequest &request) const;

    void reset();

private:
    struct Domain {
        std::string name;
        double period_ns = 0.0;
        bool enabled = false;
        bool idle = true;
        bool pending_change = false;
        double pending_period_ns = 0.0;
    };
    int index_of(const std::string &name) const;

    std::vector<Domain> domains_;
    std::vector<std::string> names_;
    std::map<std::string, uint32_t> ip_domain_;
    std::map<uint16_t, uint32_t> master_domain_;
    PllModel *pll_ = nullptr;
};

} // namespace autovsoc
