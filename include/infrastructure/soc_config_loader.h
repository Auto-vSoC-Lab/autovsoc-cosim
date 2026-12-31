#pragma once

#include <string>

#include "infrastructure/soc_config.h"

namespace autovsoc {

bool load_soc_config(const std::string &path, SocConfig &out,
                     std::string *err = nullptr);
bool validate_soc_config(const SocConfig &cfg, std::string *err = nullptr);
std::string dump_soc_config(const SocConfig &cfg);

} // namespace autovsoc
