#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <openssl/crypto.h>

namespace autovsoc {

// RAII buffer that cleanses its contents on destruction, reassignment and
// clear(), covering normal, error and cancellation paths. This is a
// software-model hygiene helper, not a claim of silicon security or
// side-channel resistance.
class SecureBuffer {
public:
    SecureBuffer() = default;

    explicit SecureBuffer(size_t n)
    {
        resize(n);
    }

    ~SecureBuffer()
    {
        cleanse();
    }

    SecureBuffer(const SecureBuffer &) = delete;
    SecureBuffer &operator=(const SecureBuffer &) = delete;

    SecureBuffer(SecureBuffer &&other) noexcept
        : buf_(std::move(other.buf_))
    {
        other.buf_.clear();
    }

    SecureBuffer &operator=(SecureBuffer &&other) noexcept
    {
        if (this != &other) {
            cleanse();
            buf_ = std::move(other.buf_);
            other.buf_.clear();
        }
        return *this;
    }

    void resize(size_t n)
    {
        cleanse();
        buf_.assign(n, 0);
    }

    void clear()
    {
        cleanse();
    }

    uint8_t *data()
    {
        return buf_.empty() ? nullptr : buf_.data();
    }

    const uint8_t *data() const
    {
        return buf_.empty() ? nullptr : buf_.data();
    }

    size_t size() const
    {
        return buf_.size();
    }

    bool empty() const
    {
        return buf_.empty();
    }

    uint8_t &operator[](size_t i)
    {
        return buf_[i];
    }

    uint8_t operator[](size_t i) const
    {
        return buf_[i];
    }

private:
    void cleanse()
    {
        if (!buf_.empty()) {
            OPENSSL_cleanse(buf_.data(), buf_.capacity());
            buf_.clear();
        }
    }

    std::vector<uint8_t> buf_;
};

} // namespace autovsoc
