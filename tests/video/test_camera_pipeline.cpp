#include <systemc>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ips/video/camera_ctrl.h"
#include "ips/video/csi_rx.h"
#include "ips/video/deserializer.h"
#include "ips/video/i2c_camera.h"
#include "ips/display/dpu_ip.h"
#include "ips/isp/isp_ip.h"
#include "ips/ldc/ldc_ip.h"
#include "interconnect/dma_fabric.h"
#include "memory/memory_service.h"
#include "memory/video_sram.h"

using namespace autovsoc;

static int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                         #cond);                                             \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void test_video_sram()
{
    VideoSramPool pool(0x20000000ULL, 0x4000, 2);
    uint32_t id1 = 0, id2 = 0, id3 = 0;
    uint64_t a1 = 0, a2 = 0, a3 = 0;
    CHECK(pool.allocate(0, &id1, &a1) == VideoSramPool::Error::InvalidSize);
    CHECK(pool.allocate(5000, &id1, &a1) == VideoSramPool::Error::Ok);
    CHECK(a1 == 0x20000000ULL && id1 == 1);
    CHECK(pool.allocated_bytes() == 8192);
    CHECK(pool.allocate(100, &id2, &a2) == VideoSramPool::Error::Ok);
    CHECK(a2 == 0x20002000ULL && id2 == 2);
    CHECK(pool.allocate(100, &id3, &a3) ==
          VideoSramPool::Error::TooManyBuffers);

    uint8_t w[4] = { 1, 2, 3, 4 };
    uint8_t r[4] = {};
    CHECK(pool.write(static_cast<uint32_t>(a1), w, sizeof w));
    CHECK(pool.read(static_cast<uint32_t>(a1), r, sizeof r));
    CHECK(std::memcmp(w, r, sizeof w) == 0);
    CHECK(!pool.write(0x20003000u, w, sizeof w)); // unallocated gap
    CHECK(!pool.read(0x20003000u, r, sizeof r));
    CHECK(!pool.write(0x20000000u, w, 8193)); // crosses buffer end

    CHECK(pool.release(id1) == VideoSramPool::Error::Ok);
    CHECK(pool.release(id1) == VideoSramPool::Error::InvalidId);
    CHECK(pool.used_buffers() == 1 && pool.allocated_bytes() == 4096);
    CHECK(pool.allocate(4096, &id3, &a3) == VideoSramPool::Error::Ok);
    CHECK(a3 == 0x20000000ULL);
    pool.reset();
    CHECK(pool.used_buffers() == 0 && pool.allocated_bytes() == 0);
}

static void test_camera_sensor_and_link()
{
    I2cCamera cam;
    uint16_t v = 0;
    CHECK(cam.i2c_read(cam.address(), I2cCamera::kRegChipId, &v));
    CHECK(v == I2cCamera::kChipId);
    CHECK(!cam.i2c_write(0x37, I2cCamera::kRegMode, 0)); // NACK
    CHECK(!cam.i2c_write(cam.address(), I2cCamera::kRegMode, 2));
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegMode, 0));
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegWidth, 8));
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegHeight, 8));
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegSeed, 1));
    std::vector<uint8_t> frame;
    CHECK(!cam.generate_frame(1, frame)); // stream disabled
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegStream, 1));
    CHECK(cam.generate_frame(1, frame));
    CHECK(frame.size() == 8 * 8 * 3);

    // RAW12 packing round-trip for odd width.
    I2cCamera raw;
    CHECK(raw.i2c_write(raw.address(), I2cCamera::kRegMode, 1));
    CHECK(raw.i2c_write(raw.address(), I2cCamera::kRegWidth, 5));
    CHECK(raw.i2c_write(raw.address(), I2cCamera::kRegHeight, 2));
    CHECK(raw.i2c_write(raw.address(), I2cCamera::kRegStream, 1));
    std::vector<uint8_t> raw_frame;
    uint32_t row_bytes = 0;
    CHECK(raw.generate_frame(2, raw_frame, &row_bytes));
    CHECK(row_bytes == 8 && raw_frame.size() == 16);
    uint16_t samples[5] = {};
    CHECK(camera_raw12_unpack(raw_frame.data(), row_bytes, samples, 5) == 5);
    for (uint32_t x = 0; x < 5; ++x) {
        CHECK(samples[x] == ((x * 37u + 0 * 73u + 2u * 11u) & 0xfffu));
    }

    Deserializer des(2);
    DeserializerFrame df;
    df.frame_id = 1;
    df.width = 8;
    df.height = 8;
    df.format = 0;
    df.row_bytes = 24;
    df.payload = frame;
    CHECK(!des.transmit(0, df)); // unlinked
    CHECK(des.lock(0));
    CHECK(des.state(0) == LinkState::Locked);
    CHECK(des.transmit(0, df));
    df.payload.resize(10);
    CHECK(!des.transmit(0, df));
    df.payload = frame;
    CHECK(des.link_lost(0));
    CHECK(des.link_loss_count() == 1);
    CHECK(!des.transmit(0, df));
    CHECK(des.link_reinit(0));
    CHECK(des.transmit(0, df));
    CHECK(!des.configure_inputs(0));
    CHECK(!des.configure_inputs(5));
}

static void test_csi_packets()
{
    VideoSramPool pool(0x20000000ULL, 0x10000, 8);
    uint32_t buf0 = 0, buf1 = 0;
    uint64_t addr0 = 0, addr1 = 0;
    CHECK(pool.allocate(4 * 4 * 3, &buf0, &addr0) ==
          VideoSramPool::Error::Ok);
    CHECK(pool.allocate(4 * 4 * 3, &buf1, &addr1) ==
          VideoSramPool::Error::Ok);

    I2cCamera cam;
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegMode, 0));
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegWidth, 4));
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegHeight, 4));
    CHECK(cam.i2c_write(cam.address(), I2cCamera::kRegStream, 1));
    std::vector<uint8_t> frame;
    CHECK(cam.generate_frame(7, frame));
    CHECK(frame.size() == 48);

    CsiRx csi(&pool);
    uint32_t irq_changes = 0;
    csi.on_irq_change = [&]() { irq_changes++; };
    csi.write_reg(0x04, 1);
    csi.write_reg(0x08, 0 | (1u << 2)); // vc0, 2 vcs
    csi.write_reg(0x0c, 0);
    csi.write_reg(0x10, 4);
    csi.write_reg(0x14, 4);
    csi.write_reg(0x18, 12);
    csi.write_reg(0x1c, static_cast<uint32_t>(addr0));
    csi.write_reg(0x20, 0xf);
    csi.write_reg(0x28, 0xf);
    auto pkts = make_csi_packets(0, 0, 7, 4, 4, 12, frame);
    CHECK(pkts.size() == 6);
    for (const CsiPacket &p : pkts) {
        CHECK(csi.push_packet(p));
    }
    CHECK(!csi.busy() && csi.error_code() == CsiRx::ErrorCode::None);
    CHECK(csi.frames_completed() == 1);
    CHECK(csi.last_frame_id() == 7);
    CHECK(csi.line_count() == 4);
    CHECK((csi.read_reg(0x24) & CsiRx::kIrqDone) != 0);
    CHECK(csi.irq());
    std::vector<uint8_t> got(48);
    CHECK(pool.read(static_cast<uint32_t>(addr0), got.data(), got.size()));
    CHECK(got == frame);
    csi.write_reg(0x28, 0xf);
    CHECK(csi.read_reg(0x24) == 0 && !csi.irq());

    // Second virtual channel writes a different buffer without corruption.
    CHECK(cam.generate_frame(8, frame));
    csi.write_reg(0x08, 1 | (1u << 2)); // vc1
    csi.write_reg(0x1c, static_cast<uint32_t>(addr1));
    csi.write_reg(0x28, 0xf);
    pkts = make_csi_packets(1, 0, 8, 4, 4, 12, frame);
    for (const CsiPacket &p : pkts) {
        CHECK(csi.push_packet(p));
    }
    std::vector<uint8_t> got1(48);
    CHECK(pool.read(static_cast<uint32_t>(addr1), got1.data(), got1.size()));
    CHECK(got1 == frame);
    // vc0 buffer remained its original content (still allocated).
    std::vector<uint8_t> old0(48);
    CHECK(pool.read(static_cast<uint32_t>(addr0), old0.data(), old0.size()));
    CHECK(old0 == got);

    // RAW12 input -> scalar RGB888 output.
    I2cCamera raw;
    CHECK(raw.i2c_write(raw.address(), I2cCamera::kRegMode, 1));
    CHECK(raw.i2c_write(raw.address(), I2cCamera::kRegWidth, 4));
    CHECK(raw.i2c_write(raw.address(), I2cCamera::kRegHeight, 2));
    CHECK(raw.i2c_write(raw.address(), I2cCamera::kRegStream, 1));
    std::vector<uint8_t> raw_frame;
    uint32_t rb = 0;
    CHECK(raw.generate_frame(9, raw_frame, &rb));
    csi.write_reg(0x04, 1);
    csi.write_reg(0x08, 0 | (1u << 2));
    csi.write_reg(0x0c, 1);
    csi.write_reg(0x10, 4);
    csi.write_reg(0x14, 2);
    csi.write_reg(0x18, 12);
    csi.write_reg(0x1c, static_cast<uint32_t>(addr0));
    csi.write_reg(0x28, 0xf);
    pkts = make_csi_packets(0, 1, 9, 4, 2, rb, raw_frame);
    for (const CsiPacket &p : pkts) {
        CHECK(csi.push_packet(p));
    }
    std::vector<uint8_t> rgb(24);
    CHECK(pool.read(static_cast<uint32_t>(addr0), rgb.data(), rgb.size()));
    uint16_t samples[4] = {};
    CHECK(camera_raw12_unpack(raw_frame.data(), rb, samples, 4) == 4);
    for (uint32_t x = 0; x < 4; ++x) {
        const uint8_t g = static_cast<uint8_t>((samples[x] >> 4) & 0xffu);
        CHECK(rgb[x * 3 + 0] == g && rgb[x * 3 + 1] == g &&
              rgb[x * 3 + 2] == g);
    }
    csi.write_reg(0x28, 0xf);

    // Error paths: wrong VC, wrong line order, payload length, overflow,
    // unsupported format, target range error, link loss.
    csi.write_reg(0x04, 1);
    csi.write_reg(0x08, 0 | (1u << 2));
    csi.write_reg(0x0c, 0);
    csi.write_reg(0x10, 4);
    csi.write_reg(0x14, 4);
    csi.write_reg(0x18, 12);
    csi.write_reg(0x1c, static_cast<uint32_t>(addr0));
    csi.write_reg(0x28, 0xf);
    CsiPacket bad = pkts[0];
    bad.vc = 1;
    CHECK(!csi.push_packet(bad));
    CHECK(csi.error_code() == CsiRx::ErrorCode::BadVc);
    CHECK((csi.read_reg(0x24) & CsiRx::kIrqError) != 0);
    csi.write_reg(0x28, 0xf);

    CsiPacket start = make_csi_packets(0, 0, 10, 4, 4, 12, got)[0];
    CHECK(csi.push_packet(start));
    CsiPacket line = make_csi_packets(0, 0, 10, 4, 4, 12, got)[2];
    line.line = 1; // expected line 0
    CHECK(!csi.push_packet(line));
    CHECK(csi.error_code() == CsiRx::ErrorCode::UnexpectedPacket);
    csi.write_reg(0x28, 0xf);

    CHECK(csi.push_packet(start));
    line = make_csi_packets(0, 0, 10, 4, 4, 12, got)[1];
    line.payload.pop_back();
    CHECK(!csi.push_packet(line));
    CHECK(csi.error_code() == CsiRx::ErrorCode::PayloadLength);
    csi.write_reg(0x28, 0xf);

    CHECK(csi.push_packet(start));
    line = make_csi_packets(0, 0, 10, 4, 4, 12, got)[1];
    line.line = 9;
    CHECK(!csi.push_packet(line));
    CHECK(csi.error_code() == CsiRx::ErrorCode::LineOverflow);
    CHECK(csi.overflow_count() == 1);
    CHECK((csi.read_reg(0x24) & CsiRx::kIrqOverflow) != 0);
    csi.write_reg(0x28, 0xf);

    csi.write_reg(0x0c, 2); // unsupported data type config
    CHECK(csi.error_code() == CsiRx::ErrorCode::UnsupportedFormat);
    csi.write_reg(0x28, 0xf);
    CHECK(!csi.push_packet(start));
    CHECK(csi.error_code() == CsiRx::ErrorCode::UnsupportedFormat);
    csi.write_reg(0x28, 0xf);

    csi.write_reg(0x0c, 0);
    csi.write_reg(0x1c, static_cast<uint32_t>(addr0) + 0x8000u); // unallocated
    CHECK(csi.push_packet(start));
    line = make_csi_packets(0, 0, 10, 4, 4, 12, got)[1];
    CHECK(!csi.push_packet(line));
    CHECK(csi.error_code() == CsiRx::ErrorCode::TargetError);
    csi.write_reg(0x28, 0xf);

    csi.link_lost();
    CHECK(csi.error_code() == CsiRx::ErrorCode::LinkLost);
    CHECK((csi.read_reg(0x24) & CsiRx::kIrqLink) != 0);
    CHECK(!csi.push_packet(start));
    csi.write_reg(0x28, 0xf);
    CHECK(csi.error_code() == CsiRx::ErrorCode::None);
    (void)irq_changes;
}

static void test_camera_controller()
{
    VideoSramPool pool(0x20000000ULL, 0x10000, 8);
    I2cCamera sensor;
    Deserializer des(2);
    CsiRx csi(&pool);
    CameraController ctrl(&sensor, &des, &csi, &pool);
    uint32_t irqs = 0;
    ctrl.on_irq_change = [&]() { irqs++; };

    // Driver-style MMIO sequence.
    ctrl.write_reg(0x04, 1); // ENABLE
    ctrl.write_reg(0x08, 0);
    ctrl.write_reg(0x0c, 8);
    ctrl.write_reg(0x10, 8);
    ctrl.write_reg(0x14, 0); // RGB888
    ctrl.write_reg(0x18, 5); // FRAME_ID
    ctrl.write_reg(0x1c, 3); // SEED
    ctrl.write_reg(0x20, 0); // VC0
    ctrl.write_reg(0x24, 0xf);
    ctrl.write_reg(0x04, 1 | 2); // START
    CHECK(ctrl.error_code() == CameraController::ErrorCode::None);
    CHECK((ctrl.read_reg(0x30) & 2u) != 0);
    CHECK((ctrl.read_reg(0x30) & 4u) == 0);
    CHECK(ctrl.frames_done() == 1);
    CHECK(ctrl.last_frame_id() == 5);
    CHECK(ctrl.buffer_size() == 8 * 8 * 3);
    CHECK((ctrl.read_reg(0x28) & CameraController::kIrqDone) != 0);
    CHECK(ctrl.irq());
    std::vector<uint8_t> got(ctrl.buffer_size());
    CHECK(pool.read(ctrl.buffer_addr(), got.data(), got.size()));

    std::vector<uint8_t> expected;
    CHECK(sensor.generate_frame(5, expected));
    CHECK(got == expected);
    ctrl.write_reg(0x2c, 0xf);
    CHECK(ctrl.read_reg(0x28) == 0);

    // Second capture on VC1/frame 6 (deterministic new buffer).
    ctrl.write_reg(0x08, 1);
    ctrl.write_reg(0x20, 1);
    ctrl.write_reg(0x18, 6);
    ctrl.write_reg(0x04, 1 | 2);
    CHECK((ctrl.read_reg(0x30) & 2u) != 0);
    CHECK(ctrl.last_frame_id() == 6);
    CHECK(ctrl.buffer_size() == 192);
    got.assign(ctrl.buffer_size(), 0);
    CHECK(pool.read(ctrl.buffer_addr(), got.data(), got.size()));
    CHECK(sensor.generate_frame(6, expected));
    CHECK(got == expected);

    // Link loss + reinit recoverability.
    CHECK(ctrl.inject_link_loss(0));
    CHECK(ctrl.error_code() == CameraController::ErrorCode::LinkDown);
    CHECK((ctrl.read_reg(0x28) & CameraController::kIrqLink) != 0);
    CHECK((ctrl.read_reg(0x30) & 8u) != 0);
    ctrl.write_reg(0x2c, 0xf);
    ctrl.write_reg(0x04, 1 | 16); // LINK_REINIT
    CHECK(ctrl.read_reg(0x48) == 1);
    ctrl.write_reg(0x08, 0);
    ctrl.write_reg(0x20, 0);
    ctrl.write_reg(0x18, 7);
    ctrl.write_reg(0x04, 1 | 2);
    CHECK((ctrl.read_reg(0x30) & 2u) != 0);

    // Unsupported format is explicit error (no fake success).
    ctrl.write_reg(0x14, 2);
    CHECK(ctrl.error_code() == CameraController::ErrorCode::BadConfig);
    ctrl.write_reg(0x2c, 0xf);
    ctrl.write_reg(0x14, 0);

    // Reset clears status/IRQ/link/buffer allocation.
    ctrl.write_reg(0x04, 1 | 8);
    CHECK(ctrl.read_reg(0x30) == 0);
    CHECK(ctrl.read_reg(0x28) == 0);
    CHECK(ctrl.buffer_addr() == 0);
    CHECK(pool.used_buffers() == 0);

    // Capacity error: pool too small for frame.
    VideoSramPool small(0x21000000ULL, 4096, 2);
    I2cCamera s2;
    Deserializer d2(2);
    CsiRx c2(&small);
    CameraController cap(&s2, &d2, &c2, &small);
    cap.write_reg(0x04, 1);
    cap.write_reg(0x0c, 64);
    cap.write_reg(0x10, 64);
    cap.write_reg(0x14, 0);
    cap.write_reg(0x24, 0xf);
    cap.write_reg(0x04, 1 | 2);
    CHECK(cap.error_code() == CameraController::ErrorCode::BufferCapacity);
    CHECK((cap.read_reg(0x28) & CameraController::kIrqOverflow) != 0);
    CHECK((cap.read_reg(0x30) & 2u) == 0);
    CHECK(small.used_buffers() == 0);
    (void)irqs;
}

class PoolTarget : public MemoryTarget {
public:
    explicit PoolTarget(VideoSramPool *pool) : pool_(pool) {}
    const char *name() const override { return "video_pool_target"; }
    MemoryResult read(const MemoryRequest &r) override
    {
        MemoryResult res;
        if (!pool_ || !pool_->read(static_cast<uint32_t>(r.address), r.data, r.length)) {
            res.error = MemoryError::BackendError;
            return res;
        }
        res.bytes_completed = r.length;
        return res;
    }
    MemoryResult write(const MemoryRequest &r) override
    {
        MemoryResult res;
        if (!pool_ || !pool_->write(static_cast<uint32_t>(r.address), r.data, r.length)) {
            res.error = MemoryError::BackendError;
            return res;
        }
        res.bytes_completed = r.length;
        return res;
    }

private:
    VideoSramPool *pool_;
};

static void test_camera_isp_ldc_pipeline(VideoSramPool &pool,
                                         IspModule &isp, LdcModule &ldc)
{
    pool.reset();
    uint32_t buf0 = 0, buf1 = 0, buf2 = 0;
    uint64_t addr0 = 0, addr1 = 0, addr2 = 0;
    CHECK(pool.allocate(8 * 8 * 3, &buf0, &addr0) ==
          VideoSramPool::Error::Ok);
    CHECK(pool.allocate(8 * 8 * 3, &buf1, &addr1) ==
          VideoSramPool::Error::Ok);
    CHECK(pool.allocate(8 * 8 * 3, &buf2, &addr2) ==
          VideoSramPool::Error::Ok);

    I2cCamera sensor;
    Deserializer des(2);
    CsiRx csi(&pool);
    CameraController ctrl(&sensor, &des, &csi, &pool);
    ctrl.write_reg(0x04, 1);
    ctrl.write_reg(0x0c, 8);
    ctrl.write_reg(0x10, 8);
    ctrl.write_reg(0x14, 0);
    ctrl.write_reg(0x18, 1);
    ctrl.write_reg(0x24, 0xf);
    ctrl.write_reg(0x04, 1 | 2);
    CHECK((ctrl.read_reg(0x30) & 2u) != 0);

    // Copy camera-captured frame into buf0 via a controller capture using
    // pool-backed destination is controller-owned; use CSI output buffer and
    // copy to buf0 for the ISP input (avoids freeing the camera buffer).
    std::vector<uint8_t> frame(192);
    CHECK(pool.read(ctrl.buffer_addr(), frame.data(), frame.size()));
    CHECK(pool.write(static_cast<uint32_t>(addr0), frame.data(), frame.size()));
    ctrl.write_reg(0x04, 1 | 4); // release camera buffer

    // ISP RGB888 -> RGB888 pass-through.
    isp.set_profile(SimProfile::Functional);
    isp.reset();
    isp.write_reg(0x00, static_cast<uint32_t>(addr0));
    isp.write_reg(0x04, static_cast<uint32_t>(addr1));
    isp.write_reg(0x08, 8);
    isp.write_reg(0x0c, 8);
    isp.write_reg(0x10, 24);
    isp.write_reg(0x14, 24);
    isp.write_reg(0x18, 0);
    isp.write_reg(0x1c, 0);
    isp.write_reg(0x20, 1);
    isp.write_reg(0x2c, 3);
    isp.write_reg(0x34, 3);
    isp.write_reg(0x24, 1);
    CHECK((isp.read_reg(0x28) & 1u) != 0);
    CHECK((isp.read_reg(0x30) & 1u) != 0);
    std::vector<uint8_t> isp_out(192);
    CHECK(pool.read(static_cast<uint32_t>(addr1), isp_out.data(),
                    isp_out.size()));
    CHECK(isp_out == frame);
    isp.write_reg(0x34, 3);

    // LDC identity copy.
    ldc.set_profile(SimProfile::Functional);
    ldc.reset();
    ldc.write_reg(0x00, static_cast<uint32_t>(addr1));
    ldc.write_reg(0x04, static_cast<uint32_t>(addr2));
    ldc.write_reg(0x08, 8);
    ldc.write_reg(0x0c, 8);
    ldc.write_reg(0x10, 8);
    ldc.write_reg(0x14, 8);
    ldc.write_reg(0x18, 24);
    ldc.write_reg(0x1c, 24);
    ldc.write_reg(0x20, 0);
    ldc.write_reg(0x24, 0);
    ldc.write_reg(0x28, 0);
    ldc.write_reg(0x2c, 0);
    ldc.write_reg(0x38, 3);
    ldc.write_reg(0x40, 3);
    ldc.write_reg(0x30, 1);
    CHECK((ldc.read_reg(0x34) & 1u) != 0);
    CHECK((ldc.read_reg(0x3c) & 1u) != 0);
    std::vector<uint8_t> ldc_out(192);
    CHECK(pool.read(static_cast<uint32_t>(addr2), ldc_out.data(),
                    ldc_out.size()));
    CHECK(ldc_out == frame);

    // End-to-end camera -> ISP -> LDC -> DPU display golden path.
    uint32_t buf3 = 0;
    uint64_t addr3 = 0;
    CHECK(pool.allocate(8 * 8 * 4, &buf3, &addr3) ==
          VideoSramPool::Error::Ok);
    SocAddressMap map;
    AddressRegion region;
    region.id = "video_sram";
    region.name = "Video SRAM";
    region.base = pool.base();
    region.size = pool.capacity();
    region.kind = RegionKind::Ram;
    region.owner = "systemc";
    region.cpu_access = "none";
    region.dma_access = "rw";
    region.backend = "hardware_local";
    region.security_policy = "none";
    region.reset_policy = "video";
    region.mapping_owner = "none";
    std::string map_err;
    CHECK(map.add_region(region, &map_err));
    PoolTarget pool_target(&pool);
    MemoryService mem(&map);
    CHECK(mem.attach_target("video_sram", &pool_target, &map_err));
    DmaFabric fabric(map, mem);
    DpuIp dpu(&fabric);
    std::string err;
    CHECK(dpu.configure_output(8, 8, 32, &err));
    dpu.set_output_addr(addr3);
    DpuPlane plane;
    plane.enable = true;
    plane.addr = addr2;
    plane.width = 8;
    plane.height = 8;
    plane.stride = 24;
    plane.format = 0; // RGB888
    plane.opacity = 255;
    CHECK(dpu.set_plane(0, plane, &err));
    std::vector<uint8_t> display_frame;
    dpu.on_frame = [&](const std::vector<uint8_t> &f) { display_frame = f; };
    CHECK(dpu.commit(&err));
    CHECK(dpu.frames_done() == 1);
    CHECK(display_frame.size() == 8 * 8 * 4);
    for (uint32_t y = 0; y < 8; ++y) {
        for (uint32_t x = 0; x < 8; ++x) {
            const uint32_t i = y * 24 + x * 3;
            const uint32_t o = y * 32 + x * 4;
            CHECK(display_frame[o + 0] == frame[i + 2]);
            CHECK(display_frame[o + 1] == frame[i + 1]);
            CHECK(display_frame[o + 2] == frame[i + 0]);
            CHECK(display_frame[o + 3] == 0xff);
        }
    }
    std::vector<uint8_t> dpu_mem(8 * 8 * 4);
    CHECK(pool.read(static_cast<uint32_t>(addr3), dpu_mem.data(),
                    dpu_mem.size()));
    CHECK(dpu_mem == display_frame);
    ctrl.write_reg(0x04, 1 | 4);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    VideoSramPool pool(0x20000000ULL, 0x10000, 16);
    IspModule isp("isp", &pool);
    LdcModule ldc("ldc", &pool);
    isp.reset();
    ldc.reset();
    sc_core::sc_start(sc_core::SC_ZERO_TIME);

    test_video_sram();
    test_camera_sensor_and_link();
    test_csi_packets();
    test_camera_controller();
    test_camera_isp_ldc_pipeline(pool, isp, ldc);
    if (failures) {
        std::fprintf(stderr, "CAMERA TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL CAMERA TESTS PASSED\n");
    return 0;
}
