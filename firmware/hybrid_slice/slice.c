#include <stdint.h>
#include <stddef.h>

#define UART0 0x20000000u
#define UART_LCR_H 0x2cu
#define UART_CR 0x30u

#define ISP_BASE   0x22100000ULL
#define LDC_BASE   0x22200000ULL
#define HSM_BASE   0x24000000ULL
#define SMMU_BASE  0x22300000ULL
#define SYSCTRL    0x10000000ULL
#define GICD_BASE  0x11000000ULL
#define GICR_BASE  0x110a0000ULL

#define DRAM_BASE  0x80000000ULL
#define STRABT_BASE 0x80004000ULL
#define STRABT_BYTES 0x4000u
#define PT_BASE     0x81000000ULL
#define SRC_PA      0x80020000ULL
#define DST_PA      0x80021000ULL
#define ALT_PA      0x80030000ULL
#define IOVA_SRC    0x90000000ULL
#define IOVA_DST    0x90001000ULL
#define SHARED_PHYS 0x80001000ULL
#define MODE_PHYS   0x80000000ULL
#define STAGE_PHYS  0x80000004ULL

#define STREAM_ISP 0x10u
#define STREAM_LDC 0x11u
#define STREAM_SIP 0x12u

#define SLICE_OK 0u

struct Shared {
    volatile uint32_t cmd;
    volatile uint32_t arg0;
    volatile uint32_t arg1;
    volatile uint32_t result;
    volatile uint32_t done;
    volatile uint32_t magic;
};

static volatile struct Shared *const sh =
    (volatile struct Shared *)SHARED_PHYS;
static volatile uint32_t *const stage_ptr = (volatile uint32_t *)STAGE_PHYS;
static volatile uint32_t *const mode_ptr = (volatile uint32_t *)MODE_PHYS;

static void dsb_sy(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static void dmb_ish(void) { __asm__ volatile("dmb ish" ::: "memory"); }
static void isb(void) { __asm__ volatile("isb" ::: "memory"); }

static void uart_init(void)
{
    *(volatile uint32_t *)(UART0 + UART_LCR_H) = 0x70u;
    *(volatile uint32_t *)(UART0 + UART_CR) = 0x301u;
}

static void uart_putc(char c)
{
    *(volatile uint32_t *)UART0 = (uint32_t)(unsigned char)c;
}

static void uart_puts(const char *s)
{
    while (*s) {
        uart_putc(*s++);
    }
}

static void uart_hex(uint64_t v)
{
    static const char hex[] = "0123456789abcdef";
    uart_puts("0x");
    for (int i = 60; i >= 0; i -= 4) {
        uart_putc(hex[(v >> i) & 0xf]);
    }
}

static void uart_dec(uint32_t v)
{
    char buf[12];
    int i = 0;
    if (v == 0) {
        uart_putc('0');
        return;
    }
    while (v && i < (int)sizeof(buf)) {
        buf[i++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (i > 0) {
        uart_putc(buf[--i]);
    }
}

static uint32_t rd32(uint64_t base, uint32_t off)
{
    return *(volatile uint32_t *)(base + off);
}

static void wr32(uint64_t base, uint32_t off, uint32_t v)
{
    *(volatile uint32_t *)(base + off) = v;
}

static uint64_t rd64(uint64_t base, uint32_t off)
{
    return *(volatile uint64_t *)(base + off);
}

static void wr64(uint64_t base, uint32_t off, uint64_t v)
{
    *(volatile uint64_t *)(base + off) = v;
}

static uint64_t mpidr(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(v));
    return v & 0xff;
}

static uint64_t current_el(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(v));
    return (v >> 2) & 3;
}

static void fail(uint32_t code, const char *msg)
{
    uart_puts("SLICE_FAIL ");
    uart_puts(msg);
    uart_puts(" code=");
    uart_dec(code);
    uart_puts("\nSLICE_RESULT FAIL\n");
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static void check(int cond, uint32_t code, const char *msg)
{
    if (!cond) {
        fail(code, msg);
    }
}

/* ---- CPU1 requester test service ---- */
static void cpu1_service(void)
{
    uint32_t seen = 0;
    for (;;) {
        uint32_t cmd = sh->cmd;
        if (cmd != 0 && cmd != seen) {
            uint32_t result = 0;
            if (cmd == 1) {
                /* HIGH INV_CMD without a staged LOW from this requester. */
                wr32(SMMU_BASE, 0x1c, 0);
                dmb_ish();
                result = rd32(SMMU_BASE, 0x30);
            } else if (cmd == 2) {
                /* W1C global fault latch, then read global IOVA with no
                 * requester snapshot; must not see CPU0's snapshot. */
                wr32(SMMU_BASE, 0x40, 1);
                dmb_ish();
                result = rd32(SMMU_BASE, 0x50);
            }
            sh->result = result;
            seen = cmd;
            dmb_ish();
            sh->done = 1;
        }
        __asm__ volatile("yield");
    }
}

static uint32_t cpu1_cmd(uint32_t cmd)
{
    sh->done = 0;
    sh->result = 0;
    dmb_ish();
    sh->cmd = cmd;
    dmb_ish();
    for (uint32_t i = 0; i < 20000000u; i++) {
        if (sh->done) {
            return sh->result;
        }
        __asm__ volatile("yield");
    }
    fail(900 + cmd, "cpu1 timeout");
    return 0;
}

/* ---- SMMU guest driver ---- */
static uint32_t smmu_poll_status(void)
{
    uint32_t st = 0;
    for (uint32_t i = 0; i < 1000; i++) {
        st = rd32(SMMU_BASE, 0x30);
        if ((st & 1u) == 0) {
            return st;
        }
    }
    return st | 0x80000000u;
}

static void smmu_inv_cmd(uint32_t low, uint32_t high, uint32_t *status)
{
    wr32(SMMU_BASE, 0x18, low);
    wr32(SMMU_BASE, 0x1c, high);
    uint32_t st = smmu_poll_status();
    if (status) {
        *status = st;
    }
}

static void smmu_ctx_record(uint16_t stream, uint64_t cfg, uint64_t ttbr,
                            uint64_t wbase, uint64_t wsize, uint64_t widths)
{
    volatile uint64_t *r = (volatile uint64_t *)(STRABT_BASE + (uint64_t)stream * 64ull);
    r[0] = cfg;
    r[1] = ttbr;
    r[2] = wbase;
    r[3] = wsize;
    r[4] = widths;
    r[5] = 0;
    r[6] = 0;
    r[7] = 0;
}

static void smmu_setup_bypass_contexts(void)
{
    for (uint64_t i = 0; i < STRABT_BYTES / 8; i++) {
        ((volatile uint64_t *)STRABT_BASE)[i] = 0;
    }
    /* CFG: ENABLE=1, MODE=BYPASS(01), SEC_ALLOWED=both, R/W context. */
    uint64_t bypass_cfg = 1ull | (1ull << 1) | (3ull << 4) | (1ull << 6) | (1ull << 7);
    smmu_ctx_record(STREAM_ISP, bypass_cfg, 0, 0, 0, 0);
    smmu_ctx_record(STREAM_LDC, bypass_cfg, 0, 0, 0, 0);
    smmu_ctx_record(STREAM_SIP, bypass_cfg, 0, 0, 0, 0);
    dsb_sy();
    wr32(SMMU_BASE, 0x00, 1);
    wr64(SMMU_BASE, 0x08, STRABT_BASE);
    wr32(SMMU_BASE, 0x10, STRABT_BYTES);
    uint32_t st = 0;
    smmu_inv_cmd(1u, 0u, &st); /* ALL */
    check((st & 3u) == 0, 100, "smmu inv all");
}

/* ---- Memory helpers ---- */
static void fill_bytes(uint64_t addr, uint8_t v, uint32_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)addr;
    for (uint32_t i = 0; i < len; i++) {
        p[i] = v;
    }
}

static int bytes_equal(uint64_t a, uint64_t b, uint32_t len)
{
    volatile uint8_t *pa = (volatile uint8_t *)a;
    volatile uint8_t *pb = (volatile uint8_t *)b;
    for (uint32_t i = 0; i < len; i++) {
        if (pa[i] != pb[i]) {
            return 0;
        }
    }
    return 1;
}

/* ---- ISP driver ---- */
static void isp_configure(uint64_t src, uint64_t dst, uint32_t w, uint32_t h,
                          uint32_t sstride, uint32_t dstride, uint32_t sfmt,
                          uint32_t dfmt, uint32_t irq_en)
{
    wr32(ISP_BASE, 0x00, (uint32_t)src);
    wr32(ISP_BASE, 0x04, (uint32_t)dst);
    wr32(ISP_BASE, 0x08, w);
    wr32(ISP_BASE, 0x0c, h);
    wr32(ISP_BASE, 0x10, sstride);
    wr32(ISP_BASE, 0x14, dstride);
    wr32(ISP_BASE, 0x18, sfmt);
    wr32(ISP_BASE, 0x1c, dfmt);
    wr32(ISP_BASE, 0x20, 1);
    wr32(ISP_BASE, 0x2c, irq_en);
}

static uint32_t isp_start_and_poll(void)
{
    wr32(ISP_BASE, 0x24, 1);
    uint32_t st = 0;
    for (uint32_t i = 0; i < 5000000u; i++) {
        st = rd32(ISP_BASE, 0x28);
        if (st & 3u) {
            return st;
        }
        __asm__ volatile("yield");
    }
    return st;
}

/* ---- LDC driver ---- */
static uint32_t ldc_run_identity(uint64_t src, uint64_t dst, uint32_t w,
                                 uint32_t h)
{
    wr32(LDC_BASE, 0x00, (uint32_t)src);
    wr32(LDC_BASE, 0x04, (uint32_t)dst);
    wr32(LDC_BASE, 0x08, w);
    wr32(LDC_BASE, 0x0c, h);
    wr32(LDC_BASE, 0x10, w);
    wr32(LDC_BASE, 0x14, h);
    wr32(LDC_BASE, 0x18, w * 3u);
    wr32(LDC_BASE, 0x1c, w * 3u);
    wr32(LDC_BASE, 0x20, 0);
    wr32(LDC_BASE, 0x24, 0);
    wr32(LDC_BASE, 0x28, 0);
    wr32(LDC_BASE, 0x2c, 0);
    wr32(LDC_BASE, 0x38, 3);
    wr32(LDC_BASE, 0x30, 1);
    uint32_t st = 0;
    for (uint32_t i = 0; i < 5000000u; i++) {
        st = rd32(LDC_BASE, 0x34);
        if (st & 3u) {
            return st;
        }
        __asm__ volatile("yield");
    }
    return st;
}

/* ---- SIP/HSM driver ---- */
static const uint8_t kShaAbc[32] = {
    0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
    0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
    0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
    0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
};

static uint32_t sip_run_sha256(uint64_t src, uint64_t dst, uint32_t len,
                               uint32_t timed_poll)
{
    wr32(HSM_BASE, 0x14, (uint32_t)src);
    wr32(HSM_BASE, 0x18, (uint32_t)dst);
    wr32(HSM_BASE, 0x1c, len);
    wr32(HSM_BASE, 0x30, 7);
    wr32(HSM_BASE, 0x34, 7);
    wr32(HSM_BASE, 0x10, 1); /* SHA256 */
    uint32_t st = rd32(HSM_BASE, 0x0c);
    if (timed_poll) {
        check((st & 1u) != 0, 300, "sip busy not observed");
    }
    for (uint32_t i = 0; i < 5000000u; i++) {
        st = rd32(HSM_BASE, 0x0c);
        if ((st & 1u) == 0) {
            return st;
        }
        __asm__ volatile("yield");
    }
    return st;
}

/* ---- Page tables for non-identity IOVA_SRC/IOVA_DST ---- */
static void write_table_desc(uint64_t *slot, uint64_t next_pa)
{
    *slot = 1ull | (1ull << 1) | (next_pa & (((1ull << 28) - 1) << 12));
}

static void write_leaf_desc(uint64_t *slot, uint64_t pa_page, int r, int w)
{
    uint64_t v = 1ull | (pa_page & (((1ull << 28) - 1) << 12));
    if (r) v |= 1ull << 2;
    if (w) v |= 1ull << 3;
    v |= 1ull << 4; /* U */
    v |= 1ull << 5; /* S */
    v |= 1ull << 6; /* NS */
    *slot = v;
}

static uint64_t *l0_table(void) { return (uint64_t *)PT_BASE; }
static uint64_t *l1_table(void) { return (uint64_t *)(PT_BASE + 0x2000); }
static uint64_t *l2_table(void) { return (uint64_t *)(PT_BASE + 0x3000); }

static void setup_page_tables_once(void)
{
    for (uint32_t i = 0; i < 0x4000 / 8; i++) {
        ((volatile uint64_t *)PT_BASE)[i] = 0;
    }
    uint32_t l0_src = (uint32_t)((IOVA_SRC >> 30) & 0x3ffu);
    uint32_t l1_src = (uint32_t)((IOVA_SRC >> 21) & 0x1ffu);
    uint32_t l2_src = (uint32_t)((IOVA_SRC >> 12) & 0x1ffu);
    uint32_t l2_dst = (uint32_t)((IOVA_DST >> 12) & 0x1ffu);
    write_table_desc(&l0_table()[l0_src], PT_BASE + 0x2000u);
    write_table_desc(&l1_table()[l1_src], PT_BASE + 0x3000u);
    write_leaf_desc(&l2_table()[l2_src], SRC_PA, 1, 1);
    write_leaf_desc(&l2_table()[l2_dst], DST_PA, 1, 1);
    dsb_sy();
}

static void program_translate_context(uint16_t stream, uint64_t cfg)
{
    smmu_ctx_record(stream, cfg, PT_BASE, PT_BASE, 0x10000u, 0);
    dsb_sy();
}

static void make_rgb_pattern(uint64_t addr, uint32_t w, uint32_t h,
                             uint32_t stride, uint8_t salt)
{
    volatile uint8_t *p = (volatile uint8_t *)addr;
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            p[y * stride + x * 3 + 0] = (uint8_t)((x * 3 + y * 5 + salt) & 0xff);
            p[y * stride + x * 3 + 1] = (uint8_t)((x * 7 + y * 2 + salt) & 0xff);
            p[y * stride + x * 3 + 2] = (uint8_t)((x * 11 + y * 13 + salt) & 0xff);
        }
    }
}

static int verify_argb(uint64_t dst, uint32_t w, uint32_t h, uint32_t stride,
                       uint64_t rgb_src, uint32_t rgb_stride)
{
    volatile uint8_t *out = (volatile uint8_t *)dst;
    volatile uint8_t *in = (volatile uint8_t *)rgb_src;
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            uint32_t o = y * stride + x * 4;
            uint32_t i = y * rgb_stride + x * 3;
            if (out[o + 0] != in[i + 2] ||
                out[o + 1] != in[i + 1] ||
                out[o + 2] != in[i + 0] ||
                out[o + 3] != 0xff) {
                return 0;
            }
        }
    }
    return 1;
}

/* ---- Guest GICv3 IRQ mode (legacy dev500 ISP completion wire) ---- */
extern char el3_vectors[];
static volatile uint32_t g_irq_count;
static volatile uint32_t g_irq_last_status;

void gic_irq_handler(void)
{
    uint64_t iar = 0;
    __asm__ volatile("mrs %0, S3_0_C12_C12_0" : "=r"(iar)); /* ICC_IAR1_EL1 */
    uint32_t intid = (uint32_t)(iar & 0xffffffu);
    if (intid == 42u) {
        g_irq_count++;
        uint32_t st = rd32(ISP_BASE, 0x30);
        g_irq_last_status = st;
        wr32(ISP_BASE, 0x34, st | 3u);
    }
    if (intid < 1020u) {
        __asm__ volatile("msr S3_0_C12_C12_1, %0" :: "r"(iar)); /* EOIR1 */
    }
}

static void gic_init(void)
{
    /* EL1 NS system-register interface, NS bank Group1 NS enables. */
    __asm__ volatile("msr S3_0_C12_C12_5, %0" :: "r"(7ull) : "memory");
    uint32_t ctlr = rd32(GICD_BASE, 0x000);
    wr32(GICD_BASE, 0x000, ctlr | 0x3u);
    /* SPI 10 (INTID 42): Group1 NS, priority 0x80, routed to CPU0, enable. */
    uint32_t grp = rd32(GICD_BASE, 0x080 + (42u / 32u) * 4u);
    grp |= 1u << (42u % 32u);
    wr32(GICD_BASE, 0x080 + (42u / 32u) * 4u, grp);
    uint32_t pri_off = 0x400u + (42u & ~3u);
    uint32_t pri = rd32(GICD_BASE, pri_off);
    pri = (pri & ~(0xffu << ((42u % 4u) * 8u))) |
          (0x80u << ((42u % 4u) * 8u));
    wr32(GICD_BASE, pri_off, pri);
    wr64(GICD_BASE, 0x6000u + 42u * 8u, 0u);
    wr32(GICD_BASE, 0x100u + (42u / 32u) * 4u, 1u << (42u % 32u));
    /* Wake redistributor. */
    uint32_t waker = rd32(GICR_BASE, 0x014);
    wr32(GICR_BASE, 0x014, waker & ~2u);
    for (uint32_t i = 0; i < 100000u; i++) {
        if ((rd32(GICR_BASE, 0x014) & 4u) == 0) {
            break;
        }
    }
    __asm__ volatile("msr S3_0_C4_C6_0, %0" :: "r"(0xffull) : "memory");
    __asm__ volatile("msr S3_0_C12_C12_7, %0" :: "r"(1ull) : "memory");
    __asm__ volatile("msr vbar_el1, %0" :: "r"(el3_vectors) : "memory");
    isb();
    __asm__ volatile("msr daifclr, #2" ::: "memory");
}

/* ---- Functional slice test body ---- */
static void run_functional_tests(void)
{
    /* Guest boot/version read through legacy HSM proxy (QWP-1 preserved). */
    uart_puts("STEP hsm\n");
    uint32_t ver = rd32(HSM_BASE, 0x00);
    uart_puts("STEP hsm-done\n");
    uart_puts("GUEST_HSM_VERSION=");
    uart_hex(ver);
    uart_puts("\n");
    check(ver == 0x00010000u, 1, "hsm version");

    /* SMMU MMIO 32-bit LOW/HIGH and native 64-bit access. */
    wr32(SMMU_BASE, 0x08, 0x12345000u);
    wr32(SMMU_BASE, 0x0c, 0x12u);
    check(rd32(SMMU_BASE, 0x08) == 0x12345000u, 2, "smmu low read");
    check(rd32(SMMU_BASE, 0x0c) == 0x12u, 3, "smmu high snapshot");
    wr64(SMMU_BASE, 0x08, STRABT_BASE);
    wr32(SMMU_BASE, 0x10, STRABT_BYTES);
    check(rd64(SMMU_BASE, 0x08) == STRABT_BASE, 4, "smmu 64-bit access");
    check(rd32(SMMU_BASE, 0x08) == (uint32_t)STRABT_BASE, 5, "smmu low split");
    check(rd32(SMMU_BASE, 0x0c) == (uint32_t)(STRABT_BASE >> 32),
          6, "smmu high split");

    /* HIGH without LOW -> INCOMPLETE_PAIR (code 8), cleared by valid cmd. */
    wr32(SMMU_BASE, 0x1c, 0);
    uint32_t st = smmu_poll_status();
    check((st & 2u) && ((st >> 8) & 0xfu) == 8u, 7, "incomplete pair");
    smmu_inv_cmd(1u, 0u, &st);
    check((st & 3u) == 0, 8, "inv all clears error");

    /* Two-vCPU requester isolation: CPU1 HIGH must not consume CPU0 LOW. */
    wr32(SMMU_BASE, 0x18, ((uint32_t)STREAM_ISP << 16) | 2u);
    uint32_t c1st = cpu1_cmd(1);
    check((c1st & 2u) && ((c1st >> 8) & 0xfu) == 8u, 9,
          "cpu1 incomplete pair");
    wr32(SMMU_BASE, 0x1c, 0);
    st = smmu_poll_status();
    check((st & 3u) == 0, 10, "cpu0 pair survived cpu1 interleave");

    /* Setup bypass contexts and run ISP/LDC/SIP jobs through SystemC fabric. */
    smmu_setup_bypass_contexts();
    uart_puts("SMMU_BYPASS_READY\n");

    /* LDC identity copy test. */
    make_rgb_pattern(SRC_PA, 8, 8, 24, 0);
    fill_bytes(DST_PA, 0, 24 * 8);
    uint32_t ldc_st = ldc_run_identity(SRC_PA, DST_PA, 8, 8);
    check((ldc_st & 1u) != 0, 20, "ldc done");
    check(bytes_equal(SRC_PA, DST_PA, 24 * 8), 21, "ldc data");
    wr32(LDC_BASE, 0x40, 3);
    uart_puts("LDC_JOB_OK\n");

    /* SIP SHA-256("abc") through fabric/SMMU. */
    uint8_t abc[3] = { 'a', 'b', 'c' };
    for (int i = 0; i < 3; i++) {
        ((volatile uint8_t *)SRC_PA)[i] = abc[i];
    }
    fill_bytes(DST_PA, 0, 32);
    uint32_t sip_st = sip_run_sha256(SRC_PA, DST_PA, 3, 0);
    check((sip_st & 1u) == 0 && rd32(HSM_BASE, 0x28) == 0, 22, "sip status");
    check((rd32(HSM_BASE, 0x2c) & 1u) != 0, 23, "sip irq");
    for (uint32_t i = 0; i < 32; i++) {
        check(((volatile uint8_t *)DST_PA)[i] == kShaAbc[i], 24, "sip digest");
    }
    wr32(HSM_BASE, 0x34, 7);
    uart_puts("SIP_JOB_OK\n");

    /* ISP bypass context identity job (RGB888 -> ARGB8888). */
    make_rgb_pattern(SRC_PA, 8, 8, 24, 0);
    fill_bytes(DST_PA, 0, 32 * 8);
    isp_configure(SRC_PA, DST_PA, 8, 8, 24, 32, 0, 1, 3);
    uint32_t isp_st = isp_start_and_poll();
    check((isp_st & 1u) != 0, 25, "isp bypass done");
    check(verify_argb(DST_PA, 8, 8, 32, SRC_PA, 24), 26, "isp bypass data");
    /* IRQ status latched; W1C. */
    check((rd32(ISP_BASE, 0x30) & 1u) != 0, 27, "isp irq status");
    wr32(ISP_BASE, 0x34, 3);
    check(rd32(ISP_BASE, 0x30) == 0, 28, "isp irq clear");
    uart_puts("ISP_BYPASS_OK\n");

    /* Fault snapshot isolation across two vCPUs (SMMU disabled ABORT). */
    wr32(SMMU_BASE, 0x00, 0);
    fill_bytes(DST_PA, 0, 32 * 8);
    isp_configure(IOVA_SRC, IOVA_DST, 8, 8, 24, 32, 0, 1, 0);
    isp_start_and_poll();
    check(rd32(ISP_BASE, 0x28) & 2u, 30, "isp expected smmu fault");
    uint32_t fs = rd32(SMMU_BASE, 0x40);
    check((fs & 1u) != 0, 31, "fault latch");
    uint32_t info = rd32(SMMU_BASE, 0x48);
    check((info & 0xfu) == 1u, 32, "fault reason smmu_disabled");
    check(((info >> 4) & 3u) == 0u, 33, "fault access read");
    check(((info >> 9) & 3u) == 3u, 34, "fault mode disabled");
    check(rd32(SMMU_BASE, 0x50) == (uint32_t)IOVA_SRC, 35, "fault iova low");
    check((rd32(SMMU_BASE, 0x54) & 0xffu) ==
              (uint32_t)((IOVA_SRC >> 32) & 0xffu), 36, "fault iova high");
    check((rd32(SMMU_BASE, 0x60) & 0xffffu) == STREAM_ISP, 37, "fault stream");
    uint32_t snap = rd32(SMMU_BASE, 0x70);
    check((snap & (1u << 16)) != 0, 38, "snapshot valid");
    uint32_t c1_iova = cpu1_cmd(2);
    check(c1_iova == 0, 39, "cpu1 sees cleared global not cpu0 snapshot");
    check(rd32(SMMU_BASE, 0x50) == (uint32_t)IOVA_SRC, 40,
          "cpu0 snapshot preserved after w1c");
    wr32(SMMU_BASE, 0x78, 1); /* release requester snapshot */
    check((rd32(SMMU_BASE, 0x70) & (1u << 16)) == 0, 41, "snapshot released");
    check(rd32(SMMU_BASE, 0x50) == 0, 42, "released reads cleared global");
    wr32(SMMU_BASE, 0x00, 1);
    uart_puts("SMMU_FAULT_SNAPSHOT_OK\n");

    /* Non-identity SMMU translation + stale TLB + invalidation. */
    setup_page_tables_once();
    uint64_t translate_cfg = 1ull | (2ull << 1) | (3ull << 4) |
                             (1ull << 6) | (1ull << 7);
    program_translate_context(STREAM_ISP, translate_cfg);
    smmu_inv_cmd(((uint32_t)STREAM_ISP << 16) | 2u, 0u, &st);
    check((st & 3u) == 0, 50, "context inv");

    make_rgb_pattern(SRC_PA, 8, 8, 24, 0);
    fill_bytes(DST_PA, 0, 32 * 8);
    fill_bytes(IOVA_DST, 0xA5, 32 * 8); /* identity sentinel */
    isp_configure(IOVA_SRC, IOVA_DST, 8, 8, 24, 32, 0, 1, 1);
    isp_st = isp_start_and_poll();
    check((isp_st & 1u) != 0, 51, "non-identity isp done");
    check(verify_argb(DST_PA, 8, 8, 32, SRC_PA, 24), 52,
          "non-identity output at PA");
    fill_bytes(IOVA_DST, 0xA5, 0); /* no-op */
    for (uint32_t i = 0; i < 32 * 8; i++) {
        check(((volatile uint8_t *)IOVA_DST)[i] == 0xA5, 53,
              "identity sentinel unchanged");
    }
    wr32(ISP_BASE, 0x34, 3);
    uart_puts("SMMU_NONIDENTITY_OK\n");

    /* Change source leaf to ALT_PA without invalidation: TLB stale miss. */
    uint32_t l2_src = (uint32_t)((IOVA_SRC >> 12) & 0x1ffu);
    write_leaf_desc(&l2_table()[l2_src], ALT_PA, 1, 1);
    make_rgb_pattern(ALT_PA, 8, 8, 24, 64);
    dsb_sy();
    fill_bytes(DST_PA, 0, 32 * 8);
    isp_configure(IOVA_SRC, IOVA_DST, 8, 8, 24, 32, 0, 1, 0);
    isp_st = isp_start_and_poll();
    check((isp_st & 1u) != 0, 54, "stale tlb isp done");
    check(verify_argb(DST_PA, 8, 8, 32, SRC_PA, 24), 55,
          "stale TLB returns old PA");
    wr32(ISP_BASE, 0x34, 3);

    /* RANGE invalidation of source page takes effect after completion. */
    wr64(SMMU_BASE, 0x20, IOVA_SRC);
    wr32(SMMU_BASE, 0x28, 1);
    smmu_inv_cmd(((uint32_t)STREAM_ISP << 16) | 3u, 0u, &st);
    check((st & 3u) == 0, 56, "range inv");
    fill_bytes(DST_PA, 0, 32 * 8);
    isp_configure(IOVA_SRC, IOVA_DST, 8, 8, 24, 32, 0, 1, 0);
    isp_st = isp_start_and_poll();
    check((isp_st & 1u) != 0, 57, "new mapping isp done");
    check(verify_argb(DST_PA, 8, 8, 32, ALT_PA, 24), 58,
          "new PA after invalidation");
    wr32(ISP_BASE, 0x34, 3);
    uart_puts("SMMU_TLB_INVALIDATION_OK\n");

    /* Invalid invalidation command paths: no side effects. */
    smmu_inv_cmd(0u, 0u, &st); /* opcode 0 */
    check((st & 2u) && ((st >> 8) & 0xfu) == 1u, 60, "bad opcode");
    wr64(SMMU_BASE, 0x20, 0xfffffff000ull);
    wr32(SMMU_BASE, 0x28, 1048576u);
    smmu_inv_cmd(((uint32_t)STREAM_ISP << 16) | 3u, 0u, &st);
    check(((st >> 8) & 0xfu) == 5u, 61, "range wrap"); /* 0xfffffff000+4GiB > 40b? */
    wr64(SMMU_BASE, 0x20, IOVA_SRC);
    wr32(SMMU_BASE, 0x28, 0u);
    smmu_inv_cmd(((uint32_t)STREAM_ISP << 16) | 3u, 0u, &st);
    check(((st >> 8) & 0xfu) == 6u, 62, "bad pages");
    smmu_inv_cmd(((uint32_t)2000u << 16) | 2u, 0u, &st);
    check(((st >> 8) & 0xfu) == 3u, 63, "unknown stream");
    /* Clear error with valid CONTEXT invalidation and verify mapping works. */
    smmu_inv_cmd(((uint32_t)STREAM_ISP << 16) | 2u, 0u, &st);
    check((st & 3u) == 0, 64, "valid inv clears error");
    fill_bytes(DST_PA, 0, 32 * 8);
    isp_configure(IOVA_SRC, IOVA_DST, 8, 8, 24, 32, 0, 1, 0);
    isp_st = isp_start_and_poll();
    check((isp_st & 1u) != 0 &&
              verify_argb(DST_PA, 8, 8, 32, ALT_PA, 24), 65,
          "mapping intact after invalid cmds");
    wr32(ISP_BASE, 0x34, 3);
    uart_puts("SMMU_INV_ERROR_PATHS_OK\n");

    /* Permission denial -> explicit fault, no destination side effect. */
    uint32_t l2_dst = (uint32_t)((IOVA_DST >> 12) & 0x1ffu);
    write_leaf_desc(&l2_table()[l2_dst], DST_PA, 1, 0); /* read-only */
    dsb_sy();
    smmu_inv_cmd(((uint32_t)STREAM_ISP << 16) | 2u, 0u, &st);
    check((st & 3u) == 0, 70, "context inv ro");
    fill_bytes(DST_PA, 0xCC, 32 * 8);
    fill_bytes(IOVA_DST, 0xA5, 32 * 8);
    isp_configure(IOVA_SRC, IOVA_DST, 8, 8, 24, 32, 0, 1, 3);
    wr32(ISP_BASE, 0x34, 3);
    isp_st = isp_start_and_poll();
    check((isp_st & 2u) != 0 && (isp_st & 1u) == 0, 71,
          "isp permission error");
    fs = rd32(SMMU_BASE, 0x40);
    check((fs & 1u) != 0, 72, "fault latched on ro");
    info = rd32(SMMU_BASE, 0x48);
    check((info & 0xfu) == 5u, 73, "fault reason permission_denied");
    check(((info >> 4) & 3u) == 1u, 74, "fault write access");
    check(((info >> 9) & 3u) == 1u, 75, "fault mode translate");
    check(rd32(SMMU_BASE, 0x50) == (uint32_t)IOVA_DST, 76,
          "fault iova dest");
    check(rd32(SMMU_BASE, 0x28) == 0, 77, "isp irq status no done");
    wr32(ISP_BASE, 0x34, 3);
    for (uint32_t i = 0; i < 32 * 8; i++) {
        check(((volatile uint8_t *)DST_PA)[i] == 0xCC, 78,
              "dest PA unchanged on fault");
        check(((volatile uint8_t *)IOVA_DST)[i] == 0xA5, 79,
              "identity sentinel unchanged on fault");
    }
    wr32(SMMU_BASE, 0x40, 1); /* W1C */
    wr32(SMMU_BASE, 0x78, 1); /* release snapshot */
    write_leaf_desc(&l2_table()[l2_dst], DST_PA, 1, 1);
    dsb_sy();
    smmu_inv_cmd(((uint32_t)STREAM_ISP << 16) | 2u, 0u, &st);
    check((st & 3u) == 0, 80, "restore rw context inv");
    uart_puts("SMMU_FAULT_NOSIDE_EFFECT_OK\n");

    /* Guest IRQ mode: GICv3 receives legacy dev500 ISP completion IRQ. */
    smmu_setup_bypass_contexts();
    gic_init();
    g_irq_count = 0;
    g_irq_last_status = 0;
    make_rgb_pattern(SRC_PA, 8, 8, 24, 0);
    fill_bytes(DST_PA, 0, 32 * 8);
    isp_configure(SRC_PA, DST_PA, 8, 8, 24, 32, 0, 1, 3);
    wr32(ISP_BASE, 0x34, 3);
    wr32(ISP_BASE, 0x24, 1);
    for (uint32_t i = 0; i < 1000000u; i++) {
        if (g_irq_count != 0) {
            break;
        }
        __asm__ volatile("yield");
    }
    check(g_irq_count == 1u, 90, "guest irq count");
    check((g_irq_last_status & 1u) != 0, 91, "guest irq status");
    check((rd32(ISP_BASE, 0x28) & 1u) != 0, 92, "guest isp done");
    check(rd32(ISP_BASE, 0x30) == 0, 93, "guest irq w1c cleared");
    check(verify_argb(DST_PA, 8, 8, 32, SRC_PA, 24), 94, "guest irq output");
    for (uint32_t i = 0; i < 100000u; i++) {
        __asm__ volatile("yield");
    }
    check(g_irq_count == 1u, 95, "no duplicate guest irq");
    wr32(ISP_BASE, 0x34, 3);
    uart_puts("GUEST_IRQ_OK\n");
}

/* ---- Timed async and reset/cancel test ---- */
static void run_timed_tests(void)
{
    uint32_t stage = *stage_ptr;
    if (stage == 0) {
        smmu_setup_bypass_contexts();
        uart_puts("TIMED_SMMU_READY\n");

        /* Async timed worker progress with SIP BUSY observable. */
        for (int i = 0; i < 3; i++) {
            ((volatile uint8_t *)SRC_PA)[i] = (uint8_t)('a' + i);
        }
        fill_bytes(DST_PA, 0, 32);
        uint32_t st = sip_run_sha256(SRC_PA, DST_PA, 3, 1);
        check((st & 1u) == 0 && rd32(HSM_BASE, 0x28) == 0, 400,
              "sip timed completion");
        check((rd32(HSM_BASE, 0x2c) & 1u) != 0, 401, "sip timed irq");
        for (uint32_t i = 0; i < 32; i++) {
            check(((volatile uint8_t *)DST_PA)[i] == kShaAbc[i], 402,
                  "sip timed digest");
        }
        wr32(HSM_BASE, 0x34, 7);
        uart_puts("ASYNC_TIMED_PROGRESS_OK\n");

        /* Start a timed ISP job, then reset APP domain during the job. */
        make_rgb_pattern(SRC_PA, 8, 8, 24, 0);
        fill_bytes(IOVA_DST, 0x66, 32 * 8); /* sentinel at dest PA (bypass) */
        isp_configure(SRC_PA, IOVA_DST, 8, 8, 24, 32, 0, 1, 3);
        wr32(ISP_BASE, 0x34, 3);
        wr32(ISP_BASE, 0x24, 1); /* START timed job */
        uint32_t busy0 = rd32(ISP_BASE, 0x28);
        check((busy0 & 1u) == 0, 403, "isp timed busy before reset");
        *stage_ptr = 1;
        dsb_sy();
        dmb_ish();
        uart_puts("APP_RESET_TRIGGER\n");
        dsb_sy();
        wr32(SYSCTRL, 0x00, 1u); /* APP domain reset */
        for (;;) {
            __asm__ volatile("wfi");
        }
    } else {
        /* After APP reset: verify cancellation/no stale completion/output. */
        uint32_t isp_status = rd32(ISP_BASE, 0x28);
        uint32_t isp_irq = rd32(ISP_BASE, 0x30);
        uint32_t smmu_ctrl = rd32(SMMU_BASE, 0x00);
        uint32_t smmu_inv = rd32(SMMU_BASE, 0x30);
        uint32_t smmu_fault = rd32(SMMU_BASE, 0x40);
        check(isp_status == 0, 410, "isp status cleared after reset");
        check(isp_irq == 0, 411, "isp irq cleared after reset");
        check(smmu_ctrl == 0, 412, "smmu ctrl reset");
        check((smmu_inv & 3u) == 0, 413, "smmu inv status reset");
        check(smmu_fault == 0, 414, "smmu fault reset");
        for (uint32_t i = 0; i < 32 * 8; i++) {
            check(((volatile uint8_t *)IOVA_DST)[i] == 0x66, 415,
                  "no destination committed before reset");
        }
        uart_puts("RESET_CANCEL_OK\n");

        /* Reinit SMMU and confirm QEMU/SystemC continue after reset. */
        smmu_setup_bypass_contexts();
        make_rgb_pattern(SRC_PA, 8, 8, 24, 0);
        fill_bytes(DST_PA, 0, 32 * 8);
        isp_configure(SRC_PA, DST_PA, 8, 8, 24, 32, 0, 1, 3);
        uint32_t st = isp_start_and_poll();
        check((st & 1u) != 0, 420, "post-reset timed isp done");
        check(verify_argb(DST_PA, 8, 8, 32, SRC_PA, 24), 421,
              "post-reset timed isp data");
        check((rd32(ISP_BASE, 0x30) & 1u) != 0, 422, "post-reset irq done");
        wr32(ISP_BASE, 0x34, 3);
        uart_puts("POST_RESET_OK\n");
    }
}

void main(void)
{
    uart_init();
    uint32_t mode = *mode_ptr;
    uart_puts("SLICE_BOOT cpu=");
    uart_hex(mpidr());
    uart_puts(" el=");
    uart_hex(current_el());
    uart_puts(" mode=");
    uart_dec(mode);
    uart_puts("\n");
    sh->magic = 0x5a5a1234u;
    if (mode == 1u) {
        run_timed_tests();
    } else {
        run_functional_tests();
    }
    uart_puts("SLICE_GUEST_DONE\n");
    uart_puts("SLICE_RESULT PASS\n");
    for (;;) {
        __asm__ volatile("wfi");
    }
}

void secondary_main(void)
{
    cpu1_service();
}
