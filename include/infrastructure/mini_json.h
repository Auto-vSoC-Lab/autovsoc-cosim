#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace autovsoc {

// Strict, small JSON subset used by the platform manifests and presets.
// Supports objects, arrays, strings, unsigned integers (decimal/0x) and bools.
struct JsonValue {
    enum class Type { Null, Bool, Integer, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    uint64_t integer = 0;
    std::string string;
    std::vector<JsonValue> array;
    std::map<std::string, JsonValue> object;

    const JsonValue *find(const std::string &key) const
    {
        if (type != Type::Object) {
            return nullptr;
        }
        auto it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }
};

bool parse_json(const std::string &text, JsonValue &out, std::string &err);
bool load_json_file(const std::string &path, JsonValue &out, std::string &err);

} // namespace autovsoc
