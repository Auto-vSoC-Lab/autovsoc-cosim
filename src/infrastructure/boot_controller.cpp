#include "infrastructure/boot_controller.h"

#include <algorithm>

namespace autovsoc {

bool BootSequenceController::add_step(const BootStep &step, std::string *err)
{
    if (step.name.empty() || !step.action) {
        if (err) {
            *err = "boot step requires name and action";
        }
        return false;
    }
    if (steps_.count(step.name)) {
        if (err) {
            *err = "duplicate boot step " + step.name;
        }
        return false;
    }
    steps_[step.name] = step;
    return true;
}

bool BootSequenceController::resolve(const std::string &name,
                                     std::vector<std::string> &stack,
                                     std::vector<std::string> &out,
                                     std::string *err) const
{
    if (std::find(stack.begin(), stack.end(), name) != stack.end()) {
        if (err) {
            *err = "boot dependency cycle at " + name;
        }
        return false;
    }
    if (std::find(out.begin(), out.end(), name) != out.end()) {
        return true;
    }
    auto it = steps_.find(name);
    if (it == steps_.end()) {
        if (err) {
            *err = "missing boot dependency " + name;
        }
        return false;
    }
    stack.push_back(name);
    for (const std::string &dep : it->second.depends_on) {
        if (!resolve(dep, stack, out, err)) {
            return false;
        }
    }
    stack.pop_back();
    out.push_back(name);
    return true;
}

bool BootSequenceController::run(std::string *err)
{
    order_.clear();
    failed_step_.clear();
    state_ = BootState::Running;
    std::vector<std::string> out;
    std::vector<std::string> keys;
    for (const auto &kv : steps_) {
        keys.push_back(kv.first);
    }
    std::sort(keys.begin(), keys.end());
    for (const std::string &name : keys) {
        std::vector<std::string> stack;
        if (!resolve(name, stack, out, err)) {
            state_ = BootState::Failed;
            return false;
        }
    }
    for (const std::string &name : out) {
        if (!steps_[name].action()) {
            failed_step_ = name;
            state_ = BootState::Failed;
            if (err) {
                *err = "boot step failed: " + name;
            }
            return false;
        }
        order_.push_back(name);
    }
    state_ = BootState::Complete;
    return true;
}

void BootSequenceController::reset()
{
    order_.clear();
    failed_step_.clear();
    state_ = BootState::Idle;
}

} // namespace autovsoc
