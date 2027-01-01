#include <systemc>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "ips/display/codec_ip.h"
#include "ips/display/dpu_ip.h"
#include "ips/display/dsc_ip.h"
#include "ips/display/edp_ctrl.h"
#include "ips/display/gpu_ip.h"
#include "ips/display/slc.h"
#include "interconnect/dma_fabric.h"
#include "memory/memory_service.h"
#include "memory/sparse_memory.h"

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

static bool setup(SocAddressMap &map, MemoryService &mem,
                  SparseMemory &target, DmaFabric *&fabric)
{
    std::string err;
    AddressRegion dram;
    dram.id = "dram";
    dram.name = "DRAM";
    dram.base = 0x80000000ull;
    dram.size = 0x80000ull;
    dram.kind = RegionKind::Ram;
    dram.owner = "qemu";
    dram.cpu_access = "rw";
    dram.dma_access = "rw";
    dram.backend = "qemu_ram";
    dram.security_policy = "none";
    dram.reset_policy = "ddr";
    dram.mapping_owner = "qemu_machine";
    if (!map.add_region(dram, &err)) return false;
    mem.set_address_map(&map);
    if (!mem.attach_target("dram", &target, &err)) return false;
    fabric = new DmaFabric(map, mem);
    return fabric != nullptr;
}

static void write_mem(SparseMemory &mem, uint64_t addr,
                      const std::vector<uint8_t> &data)
{
    MemoryRequest r;
    r.address = addr;
    r.data = const_cast<uint8_t *>(data.data());
    r.length = data.size();
    r.attributes.initiator = MemoryInitiator::Dma;
    r.access = MemoryAccessType::Write;
    CHECK(mem.write(r).ok());
}

static std::vector<uint8_t> read_mem(SparseMemory &mem, uint64_t addr,
                                     size_t len)
{
    std::vector<uint8_t> out(len);
    MemoryRequest r;
    r.address = addr;
    r.data = out.data();
    r.length = len;
    r.attributes.initiator = MemoryInitiator::Dma;
    r.access = MemoryAccessType::Read;
    CHECK(mem.read(r).ok());
    return out;
}

static void test_gpu(SparseMemory &target, DmaFabric &fabric)
{
    GpuIp gpu(&fabric, 2);
    uint32_t irqs = 0;
    gpu.on_irq_change = [&]() { irqs++; };
    std::string err;
    GpuCommand fill;
    fill.op = GpuCommand::Op::Fill;
    fill.format = 1;
    fill.dest = 0x80000000ull;
    fill.width = 4;
    fill.height = 4;
    fill.color = 0x00112233;
    CHECK(gpu.submit(fill, &err) && gpu.run_all(&err));
    CHECK(gpu.executed() == 1);
    std::vector<uint8_t> got = read_mem(target, 0x80000000ull, 4);
    CHECK(got[0] == 0x33 && got[1] == 0x22 && got[2] == 0x11 && got[3] == 0xff);
    CHECK(gpu.irq_status() & 1u);
    gpu.set_irq_enable(3);
    CHECK(gpu.irq());
    gpu.clear_irq(3);
    CHECK(!gpu.irq());

    // Copy RGB888.
    std::vector<uint8_t> rgb = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
    write_mem(target, 0x80001000ull, rgb);
    GpuCommand copy;
    copy.op = GpuCommand::Op::Copy;
    copy.format = 0;
    copy.src = 0x80001000ull;
    copy.dest = 0x80002000ull;
    copy.width = 4;
    copy.height = 1;
    CHECK(gpu.submit(copy, &err) && gpu.run_all(&err));
    got = read_mem(target, 0x80002000ull, 12);
    CHECK(got == rgb);

    // Blit with source stride > row.
    std::vector<uint8_t> wide(32);
    for (uint32_t i = 0; i < wide.size(); ++i) {
        wide[i] = static_cast<uint8_t>(i + 1);
    }
    write_mem(target, 0x80003000ull, wide);
    GpuCommand blit;
    blit.op = GpuCommand::Op::Blit;
    blit.format = 1;
    blit.src = 0x80003000ull;
    blit.dest = 0x80003100ull;
    blit.width = 2;
    blit.height = 2;
    blit.src_stride = 16;
    blit.dest_stride = 8;
    CHECK(gpu.submit(blit, &err) && gpu.run_all(&err));
    got = read_mem(target, 0x80003100ull, 16);
    CHECK(std::memcmp(got.data(), wide.data(), 8) == 0);
    CHECK(std::memcmp(got.data() + 8, wide.data() + 16, 8) == 0);

    // Compose two XRGB8888 2x2 buffers; alpha 255 = src, 0 = aux.
    std::vector<uint8_t> src = { 10, 20, 30, 255, 10, 20, 30, 255,
                                 10, 20, 30, 255, 10, 20, 30, 255 };
    std::vector<uint8_t> aux = { 100, 110, 120, 255, 100, 110, 120, 255,
                                 100, 110, 120, 255, 100, 110, 120, 255 };
    write_mem(target, 0x80004000ull, src);
    write_mem(target, 0x80004100ull, aux);
    GpuCommand comp;
    comp.op = GpuCommand::Op::Compose;
    comp.format = 1;
    comp.src = 0x80004000ull;
    comp.aux = 0x80004100ull;
    comp.dest = 0x80004200ull;
    comp.width = 2;
    comp.height = 2;
    comp.alpha = 255;
    CHECK(gpu.submit(comp, &err) && gpu.run_all(&err));
    got = read_mem(target, 0x80004200ull, 16);
    CHECK(std::memcmp(got.data(), src.data(), 16) == 0);
    comp.alpha = 0;
    comp.dest = 0x80004300ull;
    CHECK(gpu.submit(comp, &err) && gpu.run_all(&err));
    got = read_mem(target, 0x80004300ull, 16);
    CHECK(std::memcmp(got.data(), aux.data(), 16) == 0);

    // Queue full, invalid config, explicit DMA error, reset.
    GpuIp q(&fabric, 2);
    CHECK(q.submit(copy, &err) && q.submit(copy, &err));
    CHECK(!q.submit(copy, &err) && err == "QUEUE_FULL");
    CHECK(q.error_code() == GpuIp::ErrorCode::QueueFull);
    q.reset();
    CHECK(q.pending() == 0 && q.error_code() == GpuIp::ErrorCode::None);
    GpuCommand bad = copy;
    bad.op = static_cast<GpuCommand::Op>(42);
    CHECK(!q.submit(bad, &err) && err == "UNSUPPORTED_OP");
    bad = copy;
    bad.format = 7;
    CHECK(!q.submit(bad, &err) && err == "UNSUPPORTED_FORMAT");
    bad = copy;
    bad.width = 0;
    CHECK(!q.submit(bad, &err) && err == "BAD_CONFIG");
    bad = copy;
    bad.src = 0x70000000ull;
    CHECK(q.submit(bad, &err));
    CHECK(!q.run_all(&err));
    CHECK(q.error_code() == GpuIp::ErrorCode::DmaError);
    (void)irqs;
}

static void test_dpu(SparseMemory &target, DmaFabric &fabric)
{
    DpuIp dpu(&fabric);
    std::string err;
    CHECK(dpu.configure_output(2, 2, 8, &err));
    dpu.set_output_addr(0x80001000ull);
    dpu.set_background(0x000000);

    // Plane0 RGB888 solid R=255; plane1 XRGB8888 solid blue B=255.
    std::vector<uint8_t> red = { 255, 0, 0 };
    std::vector<uint8_t> blue = { 255, 0, 0, 255 }; // XRGB bytes B,G,R,X
    write_mem(target, 0x80000000ull, red);
    write_mem(target, 0x80000100ull, blue);
    DpuPlane p0;
    p0.enable = true;
    p0.addr = 0x80000000ull;
    p0.width = 1; p0.height = 1;
    p0.stride = 3;
    p0.format = 0;
    p0.opacity = 255;
    CHECK(dpu.set_plane(0, p0, &err));
    DpuPlane p1;
    p1.enable = true;
    p1.addr = 0x80000100ull;
    p1.width = 1; p1.height = 1;
    p1.stride = 4;
    p1.format = 1;
    p1.opacity = 255;
    CHECK(dpu.set_plane(1, p1, &err));
    std::vector<uint8_t> sink_frame;
    dpu.on_frame = [&](const std::vector<uint8_t> &f) { sink_frame = f; };
    CHECK(dpu.commit(&err));
    CHECK(dpu.frames_done() == 1);
    CHECK(dpu.irq_status() & 1u);
    std::vector<uint8_t> out = read_mem(target, 0x80001000ull, 16);
    for (uint32_t i = 0; i < 4; ++i) {
        CHECK(out[i * 4 + 0] == 255 && out[i * 4 + 1] == 0 &&
              out[i * 4 + 2] == 0 && out[i * 4 + 3] == 255);
    }
    CHECK(sink_frame == out);
    // Opacity blend plane1 128 over red background.
    p1.opacity = 128;
    CHECK(dpu.set_plane(1, p1, &err));
    CHECK(dpu.commit(&err));
    out = read_mem(target, 0x80001000ull, 4);
    CHECK(out[0] >= 127 && out[0] <= 129 && out[2] >= 127 && out[2] <= 128);

    // Unsupported plane format explicit error.
    p1.format = 2;
    CHECK(!dpu.set_plane(1, p1, &err) && err == "UNSUPPORTED_FORMAT");

    // Underflow via unmapped plane address.
    p1.format = 1;
    p1.addr = 0x70000000ull;
    CHECK(dpu.set_plane(1, p1, &err));
    CHECK(!dpu.commit(&err) && err == "UNDERFLOW");
    CHECK(dpu.underflow_count() == 1);
    CHECK(dpu.error_code() == DpuIp::ErrorCode::Underflow);

    // Overflow via oversized plane stride.
    DpuPlane big = p0;
    big.addr = 0x80000000ull;
    big.width = 1;
    big.height = 720;
    big.stride = 1000000;
    CHECK(dpu.set_plane(0, big, &err));
    p1.enable = false;
    CHECK(dpu.set_plane(1, p1, &err));
    CHECK(!dpu.commit(&err) && err == "OVERFLOW");
    CHECK(dpu.overflow_count() == 1);
    // Output configure overflow explicit.
    CHECK(!dpu.configure_output(1280, 720, 0x800000, &err) &&
          err == "OVERFLOW");
    dpu.reset();
    CHECK(dpu.frames_done() == 0 && dpu.underflow_count() == 0 &&
          dpu.overflow_count() == 0);
}

static void test_media(SparseMemory &target, DmaFabric &fabric)
{
    std::string err;
    // Codec pass-through encode/decode.
    std::vector<uint8_t> frame(64);
    for (uint32_t i = 0; i < frame.size(); ++i) frame[i] = static_cast<uint8_t>(i * 3);
    write_mem(target, 0x80002000ull, frame);
    CodecIp codec(&fabric, 2);
    CodecCommand cmd;
    cmd.encode = true;
    cmd.format = 0;
    cmd.src = 0x80002000ull;
    cmd.dest = 0x80002100ull;
    cmd.size = 64;
    CHECK(codec.submit(cmd, &err));
    CodecCommand cmd2 = cmd;
    cmd2.encode = false;
    cmd2.dest = 0x80002200ull;
    CHECK(codec.submit(cmd2, &err));
    CHECK(!codec.submit(cmd, &err) && err == "QUEUE_FULL");
    codec.reset();
    CHECK(codec.pending() == 0);
    CHECK(codec.submit(cmd, &err));
    CHECK(codec.submit(cmd2, &err));
    codec.set_irq_enable(3);
    CHECK(codec.run_all(&err));
    std::vector<uint8_t> a = read_mem(target, 0x80002100ull, 64);
    std::vector<uint8_t> b = read_mem(target, 0x80002200ull, 64);
    CHECK(a == frame && b == frame);
    CHECK(codec.frames_done() == 2 && codec.last_size() == 64);
    CHECK(codec.irq() && (codec.irq_status() & 1u));
    codec.clear_irq(3);
    CHECK(!codec.irq());
    CodecCommand bad = cmd;
    bad.format = 2;
    CHECK(!codec.submit(bad, &err) && err == "UNSUPPORTED_FORMAT");
    bad = cmd;
    bad.size = 0;
    CHECK(!codec.submit(bad, &err) && err == "BAD_CONFIG");
    bad = cmd;
    bad.src = 0x70000000ull;
    CHECK(codec.submit(bad, &err));
    CHECK(!codec.run_all(&err));
    CHECK(codec.error_code() == CodecIp::ErrorCode::DmaError);
    codec.reset();
    CHECK(codec.error_code() == CodecIp::ErrorCode::None);

    // DSC packet-size abstraction and state errors.
    DscIp dsc;
    CHECK(!dsc.encode(frame, a, &err) && err == "STATE_ERROR"); // Idle
    CHECK(dsc.configure(4, 4, 8, &err));
    CHECK(dsc.configured_packet_bytes() == 64);
    CHECK(dsc.encode(frame, a, &err));
    CHECK(a.size() == 64 && std::memcmp(a.data(), frame.data(), 16) == 0);
    CHECK(dsc.packets_last() == 1);
    CHECK(dsc.decode(a, b, &err));
    CHECK(b.size() == 16 && std::memcmp(b.data(), frame.data(), 16) == 0);
    CHECK(!dsc.configure(0, 4, 8, &err) && err == "BAD_CONFIG");
    dsc.reset();
    CHECK(dsc.state() == DscIp::State::Idle);

    // eDP link state machine / mode / frame handoff.
    EdpCtrl edp;
    CHECK(!edp.send_frame(frame, &err) && err == "LINK_DOWN");
    edp.power_on();
    CHECK(edp.link_state() == EdpCtrl::LinkState::Detect);
    CHECK(edp.configure_mode(1280, 720, 60, &err));
    CHECK(edp.start_training(&err));
    CHECK(edp.training_step(&err));
    CHECK(edp.link_state() == EdpCtrl::LinkState::Training);
    CHECK(edp.training_step(&err));
    CHECK(edp.training_step(&err));
    CHECK(edp.link_state() == EdpCtrl::LinkState::Trained);
    CHECK(edp.send_frame(frame, &err) && edp.frames_sent() == 1);
    CHECK(edp.link_reset(&err));
    CHECK(edp.link_state() == EdpCtrl::LinkState::Detect);
    CHECK(!edp.configure_mode(0, 720, 60, &err) && err == "BAD_CONFIG");
    CHECK(!edp.send_frame({}, &err) && err == "LINK_DOWN");
    edp.reset();
    CHECK(edp.link_state() == EdpCtrl::LinkState::Off);

    // SLC performance-only cache model.
    Slc slc(2);
    CHECK(!slc.lookup(0, 64, false)); // miss
    CHECK(slc.lookup(0, 64, false));  // hit
    CHECK(!slc.lookup(256, 64, true)); // same set, new tag miss
    CHECK(!slc.lookup(0, 64, false));  // evicted
    CHECK(slc.hits() == 1 && slc.misses() == 3 && slc.writes() == 1);
    CHECK(slc.bytes_served() == 256);
    slc.invalidate();
    slc.reset();
    CHECK(slc.hits() == 0 && slc.misses() == 0 && slc.bytes_served() == 0);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    SocAddressMap map;
    SparseMemory target(0x80000000ull, 0x80000ull);
    MemoryService mem(&map);
    DmaFabric *fabric = nullptr;
    CHECK(setup(map, mem, target, fabric));
    if (fabric) {
        test_gpu(target, *fabric);
        test_dpu(target, *fabric);
        test_media(target, *fabric);
        delete fabric;
    }
    if (failures) {
        std::fprintf(stderr, "DISPLAY TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL DISPLAY TESTS PASSED\n");
    return 0;
}
