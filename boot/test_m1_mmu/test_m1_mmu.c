// SPDX-License-Identifier: GPL-3.0-or-later
// M1 Verilator Full-SoC Test: RV32IMAC, Zba/Zbb/Zbs, KSEG0/1/2, USEG TLB, Faults, ASID, MPRV

#include <stdint.h>

#define KSEG1_IO_SYS      0xB0000000u
#define KSEG1_IO_UART_D   (*(volatile uint32_t *)0xB0001010u)
#define KSEG1_IO_UART_ST  (*(volatile uint32_t *)0xB0001014u)
#define KSEG1_IO_CACHE    (*(volatile uint32_t *)0xB0000008u)

#define MTLB_V  (1u << 0)
#define MTLB_D  (1u << 1)
#define MTLB_G  (1u << 2)
#define MTLB_R  (1u << 3)
#define MTLB_W  (1u << 4)
#define MTLB_X  (1u << 5)
#define MTLB_U  (1u << 6)
#define MTLB_C  (1u << 7)

#define CMD_TLBR        0u
#define CMD_TLBWI       1u
#define CMD_TLBWR       2u
#define CMD_TLBP        3u
#define CMD_FLUSH_ALL   4u
#define CMD_FLUSH_ASID  5u
#define CMD_FLUSH_NONGB 6u

#define CSR_WRITE(csr, val) __asm__ volatile ("csrw " #csr ", %0" :: "r"(val) : "memory")
#define CSR_READ(csr) ({ uint32_t _v; __asm__ volatile ("csrr %0, " #csr : "=r"(_v)); _v; })

extern void m1_trap_vector(void);
extern uint32_t m1_enter_umode(uint32_t arg, uint32_t user_pc, uint32_t user_sp, uint32_t *saved_ksp);
extern void m1_umode_return_trampoline(uint32_t ret_val, uint32_t saved_ksp) __attribute__((noreturn));
extern const uint8_t u_code_basic_start[], u_code_basic_end[];
extern const uint8_t u_code_fault_seg_start[], u_code_fault_seg_end[];

typedef struct {
    uint32_t ra, t0, t1, t2, t3, t4, t5, t6;
    uint32_t a0, a1, a2, a3, a4, a5, a6, a7;
    uint32_t sp_saved;
} trap_frame_t;

static volatile uint32_t g_test_stage = 0;
static volatile uint32_t g_last_cause = 0;
static volatile uint32_t g_last_mtval = 0;
static volatile uint32_t g_last_mepc  = 0;
static volatile uint32_t g_last_stat  = 0;
static volatile uint32_t g_last_hi    = 0;
static volatile uint32_t g_trap_count = 0;
static volatile uint32_t g_saved_ksp  = 0;
static volatile uint32_t g_u_ecall_a0 = 0;
static volatile uint32_t g_u_ecall_a7 = 0;
static volatile uint32_t g_allow_umode_seg_ill = 0;
static volatile uint32_t g_seg_faults = 0;
static volatile uint32_t g_ill_faults = 0;
static volatile uint32_t g_mprv_faults = 0;
static volatile uint32_t g_ipf_mepc    = 0;
static volatile uint32_t g_ipf_mtval   = 0;
static volatile uint32_t g_ipf_hi      = 0;
static volatile uint32_t g_ipf_stat    = 0;

static void uart_putc(char c)
{
    while (KSEG1_IO_UART_ST & 1u) {
    }
    KSEG1_IO_UART_D = (uint32_t)(uint8_t)c;
}

static void uart_puts(const char *s)
{
    while (*s) {
        uart_putc(*s++);
    }
}

static void fail(const char *tag)
{
    uart_puts("M1_FAIL:");
    uart_puts(tag);
    uart_putc('\n');
    while (1) {
    }
}

static void tlb_write_idx(uint32_t idx, uint32_t vpn_va, uint8_t asid, uint32_t pa, uint32_t flags)
{
    CSR_WRITE(0x7c0, idx);
    CSR_WRITE(0x7c3, (vpn_va & 0xFFFFF000u) | asid);
    CSR_WRITE(0x7c4, (pa & 0xFFFFF000u) | (flags & 0xFFu));
    CSR_WRITE(0x7c5, CMD_TLBWI);
}

static uint32_t insn_len(uint32_t pc)
{
    uint16_t hw = *(const volatile uint16_t *)pc;
    return ((hw & 3u) == 3u) ? 4u : 2u;
}

void m1_trap_handler(trap_frame_t *tf)
{
    uint32_t mcause = CSR_READ(mcause);
    uint32_t mepc   = CSR_READ(mepc);
    uint32_t mtval  = CSR_READ(mtval);
    uint32_t tstat  = CSR_READ(0x7c7);
    uint32_t thi    = CSR_READ(0x7c3);
    uint32_t mstat  = CSR_READ(mstatus);

    g_last_cause = mcause;
    g_last_mepc  = mepc;
    g_last_mtval = mtval;
    g_last_stat  = tstat;
    g_last_hi    = thi;
    g_trap_count++;

    if (mcause == 12u) {
        g_ipf_mepc  = mepc;
        g_ipf_mtval = mtval;
        g_ipf_hi    = thi;
        g_ipf_stat  = tstat;
    }

    if (mcause == 8u) {
        /* U-mode ECALL */
        g_u_ecall_a0 = tf->a0;
        g_u_ecall_a7 = tf->a7;
        m1_umode_return_trampoline(tf->a0, g_saved_ksp);
    }

    if (mcause == 15u && (tstat & 0xFu) == 3u && g_test_stage == 1u) {
        /* Expected dirty-bit trap: promote page 0xC000_0000 -> PA 0x4011_0000 with D=1 */
        tlb_write_idx(1u, 0xC0000000u, (uint8_t)(thi & 0xFFu),
                      0x40110000u, MTLB_V | MTLB_D | MTLB_R | MTLB_W | MTLB_G | MTLB_C);
        return;
    }

    if (g_test_stage == 2u && (mcause == 12u || mcause == 13u || mcause == 15u) && (tstat & 0xFu) == 1u) {
        /* Software TLB refill for USEG test pages:
         * 0x0001_0000 -> 0x4012_0000 (code page 0)
         * 0x0001_1000 -> 0x4012_1000 (code page 1 for cross-page test)
         * 0x0002_0000 -> 0x4012_2000 (user data + stack) */
        uint32_t vpn = mtval & 0xFFFFF000u;
        uint32_t pa  = 0u;
        uint32_t fl  = MTLB_V | MTLB_U | MTLB_R | MTLB_C;
        if (vpn == 0x00010000u) {
            pa = 0x40120000u;
            fl |= MTLB_X;
        } else if (vpn == 0x00011000u) {
            pa = 0x40121000u;
            fl |= MTLB_X;
        } else if (vpn == 0x00020000u) {
            pa = 0x40122000u;
            fl |= MTLB_W | MTLB_D;
        } else {
            fail("bad_umode_va");
        }
        CSR_WRITE(0x7c4, pa | fl);
        CSR_WRITE(0x7c5, CMD_TLBWR);
        return;
    }

    if (g_allow_umode_seg_ill) {
        if (mcause == 13u && (tstat & 0xFu) == 5u && (tstat & (1u << 6))) {
            g_seg_faults++;
            CSR_WRITE(mepc, mepc + insn_len(mepc));
            return;
        }
        if (mcause == 2u) {
            g_ill_faults++;
            CSR_WRITE(mepc, mepc + insn_len(mepc));
            return;
        }
    }

    if (g_test_stage == 4u && mcause == 13u && ((mstat >> 17) & 1u)) {
        /* Expected MPRV user-mode load fault while in M-mode: skip faulting load */
        g_mprv_faults++;
        CSR_WRITE(mepc, mepc + insn_len(mepc));
        return;
    }

    fail("unexp_trap");
}

static void copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        dst[i] = src[i];
    }
}

void m1_main(void)
{
    /* Flush boot slot 0 from wired entry 0 and set wired=1 for tests */
    CSR_WRITE(0x7c0, 0u);
    CSR_WRITE(0x7c5, CMD_FLUSH_ALL);
    CSR_WRITE(0x7c2, 1u);
    CSR_WRITE(mtvec, (uint32_t)m1_trap_vector);

    /* 1. Verify RV32IMAC atomics + Zba/Zbb/Zbs instructions in KSEG0 */
    volatile uint32_t atom = 10u;
    uint32_t oldv = 0u, sc_res = 1u;
    __asm__ volatile ("amoadd.w %0, %2, (%1)" : "=r"(oldv) : "r"(&atom), "r"(5u) : "memory");
    if (oldv != 10u || atom != 15u) {
        fail("amoadd");
    }
    __asm__ volatile (
        "lr.w %0, (%2)\n"
        "sc.w %1, %3, (%2)\n"
        : "=&r"(oldv), "=&r"(sc_res) : "r"(&atom), "r"(77u) : "memory"
    );
    if (oldv != 15u || sc_res != 0u || atom != 77u) {
        fail("lrsc_ok");
    }
    /* Second sc.w without preceding lr.w must fail and leave atom unchanged */
    __asm__ volatile (
        "sc.w %0, %2, (%1)\n"
        : "=&r"(sc_res) : "r"(&atom), "r"(88u) : "memory"
    );
    if (sc_res == 0u || atom != 77u) {
        fail("lrsc_inv");
    }
    /* lr.w followed by amoadd.w must invalidate reservation before sc.w */
    __asm__ volatile (
        "lr.w     %0, (%2)\n"
        "amoadd.w zero, %3, (%2)\n"
        "sc.w     %1, %3, (%2)\n"
        : "=&r"(oldv), "=&r"(sc_res) : "r"(&atom), "r"(1u) : "memory"
    );
    if (oldv != 77u || sc_res == 0u || atom != 78u) {
        fail("lrsc_amo");
    }

    uint32_t zba_r, zbb_clz, zbb_rev, zbs_r;
    __asm__ volatile ("sh2add %0, %1, %2" : "=r"(zba_r)   : "r"(3u), "r"(100u));
    __asm__ volatile ("clz    %0, %1"     : "=r"(zbb_clz) : "r"(0x00100000u));
    __asm__ volatile ("rev8   %0, %1"     : "=r"(zbb_rev) : "r"(0x12345678u));
    __asm__ volatile ("bseti  %0, %1, 5"  : "=r"(zbs_r)   : "r"(1u));
    if (zba_r != 112u || zbb_clz != 11u || zbb_rev != 0x78563412u || zbs_r != 33u) {
        fail("zba_zbb_zbs");
    }

    /* 2. KSEG0 vs KSEG1_MEM coherency / alias test */
    volatile uint32_t *p_k1 = (volatile uint32_t *)0xA0100000u; /* PA 0x6010_0000 uncached */
    volatile uint32_t *p_k0 = (volatile uint32_t *)0x80100000u; /* PA 0x4010_0000 cached */
    *p_k1 = 0xA55A1234u;
    KSEG1_IO_CACHE = 2u; /* flush D-cache */
    __asm__ volatile ("fence iorw, iorw");
    if (*p_k0 != 0xA55A1234u) {
        fail("kseg_alias");
    }

    /* 3. KSEG2 mapped + C=0 uncached + dirty-bit trap on SW & AMOADD.W */
    volatile uint32_t *p_k2 = (volatile uint32_t *)0xC0000000u;
    volatile uint32_t *p_pa = (volatile uint32_t *)0xA0110000u;
    *p_pa = 0x11223344u;
    KSEG1_IO_CACHE = 2u;
    __asm__ volatile ("fence iorw, iorw");

    /* Map KSEG2 with D=0, C=0 */
    tlb_write_idx(1u, 0xC0000000u, 0u, 0x40110000u, MTLB_V | MTLB_R | MTLB_W | MTLB_G);
    if (*p_k2 != 0x11223344u) {
        fail("kseg2_rd");
    }

    g_test_stage = 1u;
    g_trap_count = 0u;
    /* AMOADD on D=0 page must trap BEFORE modifying *p_pa, then retry and succeed after handler sets D=1 */
    uint32_t amo_old = 0u;
    __asm__ volatile ("amoadd.w %0, %2, (%1)" : "=r"(amo_old) : "r"(p_k2), "r"(0x10u) : "memory");
    if (g_trap_count != 1u || g_last_cause != 15u || g_last_mtval != 0xC0000000u ||
        (g_last_stat & 0x3Fu) != (3u | (1u << 4)) || amo_old != 0x11223344u || *p_k2 != 0x11223354u) {
        fail("amo_dirty");
    }

    /* Reset D=0 again and test normal store SW dirty trap */
    tlb_write_idx(1u, 0xC0000000u, 0u, 0x40110000u, MTLB_V | MTLB_R | MTLB_W | MTLB_G | MTLB_C);
    g_trap_count = 0u;
    *p_k2 = 0x55667788u;
    if (g_trap_count != 1u || g_last_cause != 15u || *p_pa != 0x55667788u) {
        /* Note C=1 uses D-cache writeback; flush to verify DDR2 got it */
        KSEG1_IO_CACHE = 2u;
        __asm__ volatile ("fence iorw, iorw");
        if (g_trap_count != 1u || g_last_cause != 15u || *p_pa != 0x55667788u) {
            fail("sw_dirty");
        }
    }
    g_test_stage = 0u;

    /* 4. U-mode USEG execution with software TLB refill (I-miss & D-miss) */
    uint8_t *u_code_pa = (uint8_t *)0xA0120000u; /* uncached DDR2 write directly to PA 0x4012_0000 */
    uint8_t *u_data_pa = (uint8_t *)0xA0122000u;
    copy_bytes(u_code_pa, u_code_basic_start, (uint32_t)(u_code_basic_end - u_code_basic_start));
    *(volatile uint32_t *)(u_data_pa + 0u) = 37u;
    *(volatile uint32_t *)(u_data_pa + 4u) = 0u;
    KSEG1_IO_CACHE = 3u;
    __asm__ volatile ("fence iorw, iorw");
    __asm__ volatile ("fence.i");

    CSR_WRITE(0x7c5, CMD_FLUSH_NONGB);
    CSR_WRITE(0x7c3, 1u); /* ASID = 1 */
    g_test_stage = 2u;
    g_trap_count = 0u;
    uint32_t ret = m1_enter_umode(0x00020000u, 0x00010000u, 0x00020FF0u, (uint32_t *)&g_saved_ksp);
    KSEG1_IO_CACHE = 2u;
    __asm__ volatile ("fence iorw, iorw");
    if (ret != 42u || g_u_ecall_a7 != 42u || *(volatile uint32_t *)(u_data_pa + 4u) != 42u || g_trap_count < 3u) {
        fail("umode_basic");
    }

    /* 5. Cross-page 32-bit instruction I-page-fault at 0x0001_0FFE -> 0x0001_1000 */
    CSR_WRITE(0x7c5, CMD_FLUSH_NONGB);
    /* Page 0 (0x0001_0000): 0x0FFC = c.nop (0x0001), 0x0FFE = lo16 of addi a0,a0,7 (0x0513) */
    *(volatile uint16_t *)(u_code_pa + 0x0FFCu) = 0x0001u;
    *(volatile uint16_t *)(u_code_pa + 0x0FFEu) = 0x0513u;
    /* Page 1 (0x0001_1000): 0x0000 = hi16 of addi a0,a0,7 (0x0075), 0x0002 = ecall (0x00000073) */
    volatile uint16_t *u_p1_pa = (volatile uint16_t *)0xA0121000u;
    u_p1_pa[0] = 0x0075u;
    u_p1_pa[1] = 0x0073u;
    u_p1_pa[2] = 0x0000u;
    KSEG1_IO_CACHE = 3u;
    __asm__ volatile ("fence iorw, iorw");
    __asm__ volatile ("fence.i");

    g_trap_count = 0u;
    ret = m1_enter_umode(100u, 0x00010FFCu, 0x00020FF0u, (uint32_t *)&g_saved_ksp);
    if (ret != 107u || g_last_cause != 8u || g_trap_count != 3u) {
        fail("cross_page");
    }
    /* Pre-map page 0 in wired slot 0 (< MTLB_WIRED=1 so TLBWR never evicts it),
     * unmap page 1, and assert exact cross-page fault state! */
    CSR_WRITE(0x7c5, CMD_FLUSH_NONGB);
    tlb_write_idx(0u, 0x00010000u, 1u, 0x40120000u, MTLB_V | MTLB_U | MTLB_R | MTLB_X | MTLB_C);
    CSR_WRITE(0x7c3, 1u);
    g_trap_count = 0u;
    g_ipf_mepc = g_ipf_mtval = g_ipf_hi = g_ipf_stat = 0u;
    ret = m1_enter_umode(200u, 0x00010FFCu, 0x00020FF0u, (uint32_t *)&g_saved_ksp);
    if (ret != 207u || g_trap_count != 2u ||
        g_ipf_mepc != 0x00010FFEu || g_ipf_mtval != 0x00011000u ||
        (g_ipf_hi >> 12) != 0x00011u || g_ipf_stat != 0x61u) {
        fail("cross_page2");
    }

    /* 6. U-mode segment fault (reading 0x8000_0000) & illegal CSR access (0x7C6) */
    copy_bytes(u_code_pa, u_code_fault_seg_start, (uint32_t)(u_code_fault_seg_end - u_code_fault_seg_start));
    KSEG1_IO_CACHE = 3u;
    __asm__ volatile ("fence iorw, iorw");
    __asm__ volatile ("fence.i");
    CSR_WRITE(0x7c5, CMD_FLUSH_NONGB);
    CSR_WRITE(0x7c3, 1u);
    g_allow_umode_seg_ill = 1u;
    g_seg_faults = 0u;
    g_ill_faults = 0u;
    ret = m1_enter_umode(0u, 0x00010000u, 0x00020FF0u, (uint32_t *)&g_saved_ksp);
    g_allow_umode_seg_ill = 0u;
    g_test_stage = 0u;
    if (ret != 0xCAFEu || g_seg_faults != 1u || g_ill_faults != 1u) {
        fail("u_seg_ill");
    }

    /* 7. ASID isolation + M-mode mstatus.MPRV=1, MPP=U user-space load */
    volatile uint32_t *u_p0_w = (volatile uint32_t *)0xA0122000u;
    volatile uint32_t *u_p1_w = (volatile uint32_t *)0xA0123000u;
    *u_p0_w = 0x11111111u;
    *u_p1_w = 0x22222222u;
    KSEG1_IO_CACHE = 2u;
    __asm__ volatile ("fence iorw, iorw");
    CSR_WRITE(0x7c5, CMD_FLUSH_NONGB);
    tlb_write_idx(3u, 0x00020000u, 1u, 0x40122000u, MTLB_V | MTLB_U | MTLB_R | MTLB_W | MTLB_D | MTLB_C);
    tlb_write_idx(4u, 0x00020000u, 2u, 0x40123000u, MTLB_V | MTLB_U | MTLB_R | MTLB_W | MTLB_D | MTLB_C);

    /* Enable MPRV=1 (bit 17), MPP=U (bits 12:11 = 0) and read VA 0x0002_0000 under ASID=1, ASID=2, ASID=3 (fault) */
    uint32_t val1 = 0u, val2 = 0u, val3 = 0u;
    CSR_WRITE(0x7c3, 1u);
    uint32_t m_orig = CSR_READ(mstatus);
    uint32_t m_mprv = (m_orig & ~(3u << 11)) | (1u << 17);
    CSR_WRITE(mstatus, m_mprv);
    val1 = *(volatile uint32_t *)0x00020000u;
    CSR_WRITE(mstatus, m_orig);

    CSR_WRITE(0x7c3, 2u);
    CSR_WRITE(mstatus, m_mprv);
    val2 = *(volatile uint32_t *)0x00020000u;
    CSR_WRITE(mstatus, m_orig);

    /* Now switch to ASID=3 (unmapped) and do MPRV read -> should fault & be skipped */
    g_test_stage = 4u;
    g_mprv_faults = 0u;
    CSR_WRITE(0x7c3, 3u);
    CSR_WRITE(mstatus, m_mprv);
    val3 = *(volatile uint32_t *)0x00020000u;
    CSR_WRITE(mstatus, m_orig);
    g_test_stage = 0u;
    (void)val3;

    if (val1 != 0x11111111u || val2 != 0x22222222u || g_mprv_faults != 1u ||
        (g_last_stat & (1u << 6)) == 0u) {
        fail("asid_mprv");
    }

    uart_puts("M1_MMU_PASS\n");
    while (!(KSEG1_IO_UART_ST & 2u)) {
    }
    while (1) {
    }
}
