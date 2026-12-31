#include "infrastructure/mini_json.h"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace autovsoc {

namespace {

class Parser {
public:
    explicit Parser(const std::string &text) : s_(text) {}

    bool parse(JsonValue &out, std::string &err)
    {
        skip_ws();
        if (!parse_value(out, err)) {
            return false;
        }
        skip_ws();
        if (pos_ != s_.size()) {
            err = "trailing data at offset " + std::to_string(pos_);
            return false;
        }
        return true;
    }

private:
    const std::string &s_;
    size_t pos_ = 0;

    void skip_ws()
    {
        while (pos_ < s_.size() &&
               (s_[pos_] == ' ' || s_[pos_] == '\n' || s_[pos_] == '\r' ||
                s_[pos_] == '\t')) {
            ++pos_;
        }
    }

    bool fail(const std::string &msg, std::string &err)
    {
        err = msg + " at offset " + std::to_string(pos_);
        return false;
    }

    bool parse_value(JsonValue &out, std::string &err)
    {
        skip_ws();
        if (pos_ >= s_.size()) {
            return fail("unexpected end", err);
        }
        char c = s_[pos_];
        if (c == '{') {
            return parse_object(out, err);
        }
        if (c == '[') {
            return parse_array(out, err);
        }
        if (c == '"') {
            out = JsonValue();
            out.type = JsonValue::Type::String;
            return parse_string(out.string, err);
        }
        if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = JsonValue();
            out.type = JsonValue::Type::Bool;
            out.boolean = true;
            return true;
        }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = JsonValue();
            out.type = JsonValue::Type::Bool;
            out.boolean = false;
            return true;
        }
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = JsonValue();
            return true;
        }
        if (c >= '0' && c <= '9') {
            return parse_integer(out, err);
        }
        return fail("unexpected character", err);
    }

    bool parse_object(JsonValue &out, std::string &err)
    {
        ++pos_; // {
        out = JsonValue();
        out.type = JsonValue::Type::Object;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (true) {
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != '"') {
                return fail("expected object key", err);
            }
            std::string key;
            if (!parse_string(key, err)) {
                return false;
            }
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') {
                return fail("expected ':'", err);
            }
            ++pos_;
            JsonValue value;
            if (!parse_value(value, err)) {
                return false;
            }
            if (out.object.count(key)) {
                return fail("duplicate key '" + key + "'", err);
            }
            out.object.emplace(std::move(key), std::move(value));
            skip_ws();
            if (pos_ >= s_.size()) {
                return fail("unterminated object", err);
            }
            if (s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            if (s_[pos_] != ',') {
                return fail("expected ',' or '}'", err);
            }
            ++pos_;
        }
    }

    bool parse_array(JsonValue &out, std::string &err)
    {
        ++pos_; // [
        out = JsonValue();
        out.type = JsonValue::Type::Array;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (true) {
            JsonValue value;
            if (!parse_value(value, err)) {
                return false;
            }
            out.array.push_back(std::move(value));
            skip_ws();
            if (pos_ >= s_.size()) {
                return fail("unterminated array", err);
            }
            if (s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            if (s_[pos_] != ',') {
                return fail("expected ',' or ']'", err);
            }
            ++pos_;
        }
    }

    bool parse_string(std::string &out, std::string &err)
    {
        ++pos_; // opening quote
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    return fail("bad escape", err);
                }
                char e = s_[pos_++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: return fail("unsupported escape", err);
                }
            } else if (static_cast<unsigned char>(c) < 0x20) {
                return fail("control character in string", err);
            } else {
                out.push_back(c);
            }
        }
        return fail("unterminated string", err);
    }

    bool parse_integer(JsonValue &out, std::string &err)
    {
        size_t start = pos_;
        int base = 10;
        if (s_.compare(pos_, 2, "0x") == 0 || s_.compare(pos_, 2, "0X") == 0) {
            base = 16;
            pos_ += 2;
            size_t digits = pos_;
            while (pos_ < s_.size() &&
                   ((s_[pos_] >= '0' && s_[pos_] <= '9') ||
                    (s_[pos_] >= 'a' && s_[pos_] <= 'f') ||
                    (s_[pos_] >= 'A' && s_[pos_] <= 'F'))) {
                ++pos_;
            }
            if (pos_ == digits) {
                return fail("invalid hex integer", err);
            }
        } else {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') {
                ++pos_;
            }
        }
        if (pos_ < s_.size() &&
            (s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E')) {
            return fail("floating point not supported", err);
        }
        std::string token = s_.substr(start, pos_ - start);
        errno = 0;
        char *end = nullptr;
        unsigned long long v = std::strtoull(token.c_str(), &end, base);
        if (errno == ERANGE || end == token.c_str() || *end != '\0') {
            return fail("invalid integer", err);
        }
        out = JsonValue();
        out.type = JsonValue::Type::Integer;
        out.integer = static_cast<uint64_t>(v);
        return true;
    }
};

} // namespace

bool parse_json(const std::string &text, JsonValue &out, std::string &err)
{
    Parser p(text);
    return p.parse(out, err);
}

bool load_json_file(const std::string &path, JsonValue &out, std::string &err)
{
    std::ifstream in(path);
    if (!in) {
        err = "cannot open " + path;
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return parse_json(ss.str(), out, err);
}

} // namespace autovsoc
