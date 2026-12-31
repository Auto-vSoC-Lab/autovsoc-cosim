#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <openssl/crypto.h>

namespace autovsoc {

// RAII buffer that cleanses its contents on destruction, reassignment and
// clear(), covering normal, error and cancellation paths. This is a
// software-model hygiene helper, not a claim of silicon security or
// side-channel resistance.
class SecureBuffer {
public:
    // Optional observer invoked after cleansing while elements are still
    // alive (before clear), useful for portable zeroization tests.
    using CleanseObserver = void (*)(void *ctx, const uint8_t *data,
                                     size_t size);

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
        : buf_(std::move(other.buf_)), observer_(other.observer_),
          observer_ctx_(other.observer_ctx_)
    {
        other.cleanse();
    }

    SecureBuffer &operator=(SecureBuffer &&other) noexcept
    {
        if (this != &other) {
            cleanse();
            buf_ = std::move(other.buf_);
            observer_ = other.observer_;
            observer_ctx_ = other.observer_ctx_;
            other.cleanse();
        }
        return *this;
    }

    void set_cleanse_observer(CleanseObserver obs, void *ctx = nullptr)
    {
        observer_ = obs;
        observer_ctx_ = ctx;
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
            // Only the constructed element range [0, size()) is accessed;
            // spare vector capacity is not part of the object lifetime.
            OPENSSL_cleanse(buf_.data(), buf_.size());
            if (observer_) {
                observer_(observer_ctx_, buf_.data(), buf_.size());
            }
            buf_.clear();
        }
    }

    std::vector<uint8_t> buf_;
    CleanseObserver observer_ = nullptr;
    void *observer_ctx_ = nullptr;
};

} // namespace autovsoc
