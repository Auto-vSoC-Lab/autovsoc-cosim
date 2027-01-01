#pragma once

#include <cstdint>
#include <vector>

namespace autovsoc {

enum class LinkState { Unlinked, Locked, LinkLost };

struct DeserializerFrame {
    uint32_t frame_id = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t format = 0; // 0 RGB888, 1 RAW12 (data type encoding)
    uint32_t row_bytes = 0;
    std::vector<uint8_t> payload;
};

// Protocol-level camera deserializer/link abstraction (awkward analog/PHY
// details intentionally not modeled).
class Deserializer {
public:
    static constexpr uint32_t kMaxInputs = 4;

    explicit Deserializer(uint32_t inputs = 2);

    bool configure_inputs(uint32_t inputs);
    uint32_t inputs() const { return inputs_; }

    bool lock(uint32_t input);
    bool link_lost(uint32_t input);
    bool link_reinit(uint32_t input);
    LinkState state(uint32_t input) const;

    // Validates link state and payload size before handing a frame to CSI-RX.
    bool transmit(uint32_t input, const DeserializerFrame &frame) const;

    uint32_t link_loss_count() const { return link_loss_count_; }
    void reset();

private:
    uint32_t inputs_;
    std::vector<LinkState> states_;
    uint32_t link_loss_count_ = 0;
};

} // namespace autovsoc
