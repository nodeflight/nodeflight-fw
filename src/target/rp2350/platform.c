/*
 * NodeFlight - platform for embedded control systems
 * Copyright (C) Max Sikström
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "core/platform.h"

#include "RP2350.h"

#include "hardware/resets.h"
#include "hardware/structs/clocks.h"
#include "hardware/structs/pll.h"
#include "hardware/structs/powman.h"
#include "hardware/structs/psm.h"
#include "hardware/structs/ticks.h"
#include "hardware/structs/trng.h"
#include "hardware/structs/watchdog.h"
#include "hardware/structs/xosc.h"
#include "hardware/regs/otp_data.h"

/*
 * All pages are of the RP2350 datasheet, edition 2026-11-19.
 *
 * The clocks: clk_ref from the crystal (XOSC_HZ of rp2350.pbb), clk_sys and clk_peri 150 MHz, the maximum (8.1.3, page
 * 472), from PLL_SYS, clk_usb 48 MHz from PLL_USB. The settings of the PLLs are those of the SDK: a VCO at 1500 MHz
 * with dividers 5 and 2, and one at 1200 MHz with dividers 5 and 5. The VCO takes 750 to 1600 MHz, the feedback divider
 * 16 to 320, the post dividers 1 to 7, the higher one first (8.6.3, pages 527-528).
 *
 * The flash keeps the settings of the bootrom: it tries the read command EBh in quad mode at clk_sys / 3 first, then
 * larger dividers and slower commands, until it finds an image (5.2.7, table 463, pages 343-344). At 150 MHz the first
 * gives 50 MHz, and the flash takes 133 MHz (14.3, page 1328).
 */
#define PLATFORM_SYS_VCO_HZ   UINT32_C(1500000000)
#define PLATFORM_SYS_POSTDIV1 5
#define PLATFORM_SYS_POSTDIV2 2
#define PLATFORM_SYS_HZ       (PLATFORM_SYS_VCO_HZ / (PLATFORM_SYS_POSTDIV1 * PLATFORM_SYS_POSTDIV2))

#define PLATFORM_USB_VCO_HZ   UINT32_C(1200000000)
#define PLATFORM_USB_POSTDIV1 5
#define PLATFORM_USB_POSTDIV2 5

_Static_assert(
    PLATFORM_SYS_VCO_HZ % XOSC_HZ == 0,
    "PLL_SYS not a multiple of the crystal");
_Static_assert(
    PLATFORM_USB_VCO_HZ % XOSC_HZ == 0,
    "PLL_USB not a multiple of the crystal");
_Static_assert(
    PLATFORM_SYS_VCO_HZ / XOSC_HZ >= 16 && PLATFORM_SYS_VCO_HZ / XOSC_HZ <= 320,
    "PLL_SYS out of range");
_Static_assert(
    PLATFORM_USB_VCO_HZ / XOSC_HZ >= 16 && PLATFORM_USB_VCO_HZ / XOSC_HZ <= 320,
    "PLL_USB out of range");
_Static_assert(
    PLATFORM_USB_VCO_HZ / (PLATFORM_USB_POSTDIV1 * PLATFORM_USB_POSTDIV2) == 48000000,
    "USB needs 48 MHz");
_Static_assert(
    XOSC_HZ % 1000000 == 0,
    "Ticks of 1 us need a whole number of MHz");
_Static_assert(
    XOSC_HZ <= 15000000,
    "Crystal above the range that platform_clock_config() sets");

/*
 * Startup delay of the crystal, in units of 256 cycles: 6 ms, the default of SDK 2.3.1. The datasheet takes 1 ms as
 * sufficient (8.2.4, page 507).
 */
#define PLATFORM_XOSC_DELAY (XOSC_HZ / 1000 * 6 / 256 + 1)

/*
 * Polls of one clock step before it counts as failed. Each poll takes at least one CPU cycle, at most 150 MHz: at least
 * 27 ms, against the 6 ms of the crystal. The datasheet states no lock time of the PLLs.
 */
#define PLATFORM_CLOCK_POLLS (UINT32_C(1) << 22)

/*
 * Blocks that platform_init() leaves out of its reset, as runtime_init_early_resets() of the SDK: the pads and the I/O
 * of the flash, from which the code runs, the PLLs, from which the core may run after a reset by the debugger, and
 * SYSCFG, which holds settings of the debug port.
 */
#define PLATFORM_RESETS_KEEP                                                                                           \
    (RESETS_RESET_IO_QSPI_BITS | RESETS_RESET_PADS_QSPI_BITS | RESETS_RESET_PLL_SYS_BITS | RESETS_RESET_PLL_USB_BITS | \
     RESETS_RESET_SYSCFG_BITS)

/*
 * System clock cycles between two samples of the ring oscillator of the TRNG. 20 to 25 with the shortest inverter
 * chain, the reset value, gives 192 bits in about 2 ms (12.12.2, page 1123).
 */
#define PLATFORM_TRNG_SAMPLE_CYCLES 25

#define PLATFORM_TRNG_WORDS (sizeof(trng_hw->ehr_data) / sizeof(trng_hw->ehr_data[0]))

#define PLATFORM_CHIP_ID_WORDS 2

/* In ticks of 1 us: 0.5 s */
#define PLATFORM_WATCHDOG_US UINT32_C(500000)

/*
 * In SCRATCH0, which every chip-level reset clears: power-on, brown-out and the RUN pin (7.3.1, page 451; 12.9.5, page
 * 1106). The bootrom reads SCRATCH2 to SCRATCH7 only (5.2.4, page 342).
 *
 * REASON alone does not tell that the watchdog of the firmware has expired: the bootrom restarts the chip through the
 * watchdog too, with a delay, after an update over USB (5.4.8.24, pages 362-363). It is entered over the RUN pin or a
 * power-on, as platform_has_bootloader() is false here, so the register is clear then. Code that enters it from the
 * firmware would have to clear it first.
 */
#define PLATFORM_WATCHDOG_STARTED UINT32_C(0x6e1f9a27)
#define PLATFORM_WATCHDOG_EXPIRED UINT32_C(0x94b2d05c)

/* CMSIS names it. The clocks are constant after platform_init(), so it has no update function */
uint32_t SystemCoreClock = PLATFORM_SYS_HZ;

/* Random words of the last run of the TRNG that are not handed out yet: the first platform_random_count */
static uint32_t platform_random_words[PLATFORM_TRNG_WORDS];
static uint8_t platform_random_count;

static uint32_t platform_chip_id[PLATFORM_CHIP_ID_WORDS];

static void platform_watchdog_stop(void);
static void platform_clock_config(void);
static void platform_chip_id_read(void);

void platform_init(
    void)
{
    /* Don't use priority grouping... */
    NVIC_SetPriorityGrouping(0);

    /* A reset by the watchdog or the debugger does not stop it */
    platform_watchdog_stop();
    if ((watchdog_hw->reason & WATCHDOG_REASON_TIMER_BITS) && watchdog_hw->scratch[0] == PLATFORM_WATCHDOG_STARTED) {
        watchdog_hw->scratch[0] = PLATFORM_WATCHDOG_EXPIRED;
    }

    /* A reset by the debugger resets the core only (AIRCR, page 170): stop what the previous program left running */
    reset_block_mask(RESETS_RESET_BITS & ~PLATFORM_RESETS_KEEP);

    platform_clock_config();

    /* The others stay in reset until their drivers release them */
    unreset_block_mask_wait_blocking(RESETS_RESET_TRNG_BITS);

    platform_chip_id_read();
}

void platform_post_init(
    void)
{
    if (watchdog_hw->scratch[0] != PLATFORM_WATCHDOG_EXPIRED) {
        watchdog_hw->scratch[0] = PLATFORM_WATCHDOG_STARTED;
    }
    platform_watchdog_feed();
    hw_set_bits(
        &watchdog_hw->ctrl,
        WATCHDOG_CTRL_ENABLE_BITS | WATCHDOG_CTRL_PAUSE_DBG0_BITS | WATCHDOG_CTRL_PAUSE_DBG1_BITS |
            WATCHDOG_CTRL_PAUSE_JTAG_BITS);
}

void platform_watchdog_feed(
    void)
{
    watchdog_hw->load = PLATFORM_WATCHDOG_US;
}

/*
 * Stops the watchdog, and sets what its next reset does: it restarts the power-on state machine, all but the
 * oscillators as in the SDK (7.4.3, page 454; 12.9.4, page 1106). The scratch registers survive, and a magic number in
 * SCRATCH4 makes the bootrom enter another program (5.2.4, page 342).
 */
static void platform_watchdog_stop(
    void)
{
    hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
    watchdog_hw->scratch[4] = 0;
    psm_hw->wdsel = PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS);
}

/*
 * Waits for (*reg & mask) == value, and stops at a breakpoint after PLATFORM_CLOCK_POLLS polls: a missing crystal or a
 * failed PLL stops here instead of hanging silently. Without a debugger the breakpoint escalates to a HardFault. A
 * debugger that resumes continues the wait.
 */
static __attribute__((noinline)) void platform_clock_wait(
    const volatile uint32_t *reg,
    uint32_t mask,
    uint32_t value)
{
    uint32_t polls = PLATFORM_CLOCK_POLLS;
    while ((*reg & mask) != value) {
        if (--polls == 0) {
            asm("bkpt 255");
        }
    }
}

/* Starts a PLL in the order of 8.6.4, pages 532-533: the VCO, the wait for the lock, then the post dividers */
static void platform_pll_start(
    pll_hw_t *pll,
    uint32_t reset_bits,
    uint32_t vco_hz,
    uint32_t postdiv1,
    uint32_t postdiv2)
{
    reset_block_mask(reset_bits);
    unreset_block_mask(reset_bits);
    platform_clock_wait(&resets_hw->reset_done, reset_bits, reset_bits);

    pll->cs = 1 << PLL_CS_REFDIV_LSB;
    pll->fbdiv_int = vco_hz / XOSC_HZ;
    hw_clear_bits(&pll->pwr, PLL_PWR_PD_BITS | PLL_PWR_VCOPD_BITS);
    platform_clock_wait(&pll->cs, PLL_CS_LOCK_BITS, PLL_CS_LOCK_BITS);

    pll->prim = (postdiv1 << PLL_PRIM_POSTDIV1_LSB) | (postdiv2 << PLL_PRIM_POSTDIV2_LSB);
    hw_clear_bits(&pll->pwr, PLL_PWR_POSTDIVPD_BITS);
}

/* Starts a tick of 1 us from clk_ref. The divider changes only while the generator is stopped (8.5, page 521) */
static void platform_tick_start(
    ticks_slice_hw_t *tick)
{
    hw_clear_bits(&tick->ctrl, TICKS_TIMER0_CTRL_ENABLE_BITS);
    platform_clock_wait(&tick->ctrl, TICKS_TIMER0_CTRL_RUNNING_BITS, 0);
    tick->cycles = XOSC_HZ / 1000000;
    hw_set_bits(&tick->ctrl, TICKS_TIMER0_CTRL_ENABLE_BITS);
}

/*
 * Sets the clocks from any state. After the bootrom, clk_sys runs from the ring oscillator: through clk_ref on revision
 * A2, and directly, with clk_ref divided by 5, from A3 on (C.2, pages 1349-1350). After a reset by the debugger it runs
 * from PLL_SYS. The glitchless mux of clk_ref and clk_sys changes first and is polled in SELECTED, one bit per source.
 * The auxiliary mux changes only while it is not selected, or while the clock is stopped (8.1.3.2, pages 472-473).
 */
static void platform_clock_config(
    void)
{
    clock_hw_t *ref = &clocks_hw->clk[clk_ref];
    clock_hw_t *sys = &clocks_hw->clk[clk_sys];
    clock_hw_t *peri = &clocks_hw->clk[clk_peri];
    clock_hw_t *usb = &clocks_hw->clk[clk_usb];

    /* The resuscitation of clk_sys would take the switches below for a failure */
    clocks_hw->resus.ctrl = 0;

    /* 8.2.4, page 507: range and delay before the enable */
    xosc_hw->ctrl = XOSC_CTRL_FREQ_RANGE_VALUE_1_15MHZ;
    xosc_hw->startup = PLATFORM_XOSC_DELAY;
    hw_set_bits(&xosc_hw->ctrl, XOSC_CTRL_ENABLE_VALUE_ENABLE << XOSC_CTRL_ENABLE_LSB);
    platform_clock_wait(&xosc_hw->status, XOSC_STATUS_STABLE_BITS, XOSC_STATUS_STABLE_BITS);

    /* The divider after the source: the ring oscillator may be too fast for clk_ref undivided */
    hw_write_masked(
        &ref->ctrl,
        CLOCKS_CLK_REF_CTRL_SRC_VALUE_XOSC_CLKSRC << CLOCKS_CLK_REF_CTRL_SRC_LSB,
        CLOCKS_CLK_REF_CTRL_SRC_BITS);
    platform_clock_wait(&ref->selected, UINT32_MAX, 1 << CLOCKS_CLK_REF_CTRL_SRC_VALUE_XOSC_CLKSRC);
    ref->div = 1 << CLOCKS_CLK_REF_DIV_INT_LSB;

    /* Off the PLLs, before they are reset */
    hw_clear_bits(&sys->ctrl, CLOCKS_CLK_SYS_CTRL_SRC_BITS);
    platform_clock_wait(&sys->selected, UINT32_MAX, 1 << CLOCKS_CLK_SYS_CTRL_SRC_VALUE_CLK_REF);
    hw_clear_bits(&peri->ctrl, CLOCKS_CLK_PERI_CTRL_ENABLE_BITS);
    platform_clock_wait(&peri->ctrl, CLOCKS_CLK_PERI_CTRL_ENABLED_BITS, 0);
    hw_clear_bits(&usb->ctrl, CLOCKS_CLK_USB_CTRL_ENABLE_BITS);
    platform_clock_wait(&usb->ctrl, CLOCKS_CLK_USB_CTRL_ENABLED_BITS, 0);

    platform_pll_start(
        pll_sys_hw, RESETS_RESET_PLL_SYS_BITS, PLATFORM_SYS_VCO_HZ, PLATFORM_SYS_POSTDIV1, PLATFORM_SYS_POSTDIV2);
    platform_pll_start(
        pll_usb_hw, RESETS_RESET_PLL_USB_BITS, PLATFORM_USB_VCO_HZ, PLATFORM_USB_POSTDIV1, PLATFORM_USB_POSTDIV2);

    sys->div = 1 << CLOCKS_CLK_SYS_DIV_INT_LSB;
    hw_write_masked(
        &sys->ctrl,
        CLOCKS_CLK_SYS_CTRL_AUXSRC_VALUE_CLKSRC_PLL_SYS << CLOCKS_CLK_SYS_CTRL_AUXSRC_LSB,
        CLOCKS_CLK_SYS_CTRL_AUXSRC_BITS);
    hw_set_bits(&sys->ctrl, CLOCKS_CLK_SYS_CTRL_SRC_VALUE_CLKSRC_CLK_SYS_AUX << CLOCKS_CLK_SYS_CTRL_SRC_LSB);
    platform_clock_wait(&sys->selected, UINT32_MAX, 1 << CLOCKS_CLK_SYS_CTRL_SRC_VALUE_CLKSRC_CLK_SYS_AUX);

    /* The source before the enable (pages 490 and 492) */
    peri->div = 1 << CLOCKS_CLK_PERI_DIV_INT_LSB;
    peri->ctrl = CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS << CLOCKS_CLK_PERI_CTRL_AUXSRC_LSB;
    hw_set_bits(&peri->ctrl, CLOCKS_CLK_PERI_CTRL_ENABLE_BITS);

    usb->div = 1 << CLOCKS_CLK_USB_DIV_INT_LSB;
    usb->ctrl = CLOCKS_CLK_USB_CTRL_AUXSRC_VALUE_CLKSRC_PLL_USB << CLOCKS_CLK_USB_CTRL_AUXSRC_LSB;
    hw_set_bits(&usb->ctrl, CLOCKS_CLK_USB_CTRL_ENABLE_BITS);

    /* For systime.c and the watchdog */
    platform_tick_start(&ticks_hw->ticks[TICK_TIMER0]);
    platform_tick_start(&ticks_hw->ticks[TICK_WATCHDOG]);
}

/*
 * Runs the TRNG for 192 bits, with its entropy checks. A failed check discards the run (12.12.3, page 1123), and the
 * one of the autocorrelation stops the block until a reset (page 1126), so each run starts with one. The two reads are
 * the delay that the reset needs (12.12.4.1, page 1124). The ring oscillator is stopped after the run.
 */
static void platform_random_fill(
    void)
{
    uint32_t status;
    unsigned int i;

    do {
        trng_hw->trng_sw_reset = TRNG_TRNG_SW_RESET_BITS;
        (void) trng_hw->trng_sw_reset;
        (void) trng_hw->trng_sw_reset;
        trng_hw->sample_cnt1 = PLATFORM_TRNG_SAMPLE_CYCLES;
        trng_hw->rng_icr = TRNG_RNG_ICR_BITS;
        trng_hw->rnd_source_enable = TRNG_RND_SOURCE_ENABLE_BITS;

        do {
            status = trng_hw->rng_isr;
        } while (status == 0);
    } while (status != TRNG_RNG_ISR_EHR_VALID_BITS);

    for (i = 0; i < PLATFORM_TRNG_WORDS; i++) {
        platform_random_words[i] = trng_hw->ehr_data[i];
    }
    trng_hw->rnd_source_enable = 0;
    platform_random_count = PLATFORM_TRNG_WORDS;
}

/**
 * Get a random number
 *
 * Does not have to be thread safe
 */
uint32_t platform_random_get(
    void)
{
    if (platform_random_count == 0) {
        platform_random_fill();
    }
    return platform_random_words[--platform_random_count];
}

/*
 * Copies the ID to RAM: the ECC alias of the OTP takes no unaligned access, as peripheral memory, and faults once
 * USR.DCTRL is cleared to program the OTP (13.1, page 1180). A 32-bit read returns two rows of 16 bits. CHIPID0 to
 * CHIPID3 are rows 0 to 3, the least significant first (page 1207).
 */
static void platform_chip_id_read(
    void)
{
    const volatile uint32_t *otp = (const volatile uint32_t *) (OTP_DATA_BASE + OTP_DATA_CHIPID0_ROW * 2);
    unsigned int i;

    for (i = 0; i < PLATFORM_CHIP_ID_WORDS; i++) {
        platform_chip_id[i] = otp[i];
    }
}

uint8_t platform_get_chip_id(
    const uint8_t **id)
{
    *id = (const uint8_t *) platform_chip_id;
    return sizeof(platform_chip_id);
}

/*
 * REASON and CHIP_RESET are read-only and keep their values until the next reset, so neither is stored or cleared.
 * REASON comes first: the watchdog also carries out platform_reset() and the restart by the bootrom (12.9.7, page 1110).
 * CHIP_RESET has the last chip-level reset (6.4, pages 427-429).
 */
platform_reset_cause_t platform_get_reset_cause(
    void)
{
    uint32_t reason = watchdog_hw->reason;
    uint32_t chip = powman_hw->chip_reset;

    if (watchdog_hw->scratch[0] == PLATFORM_WATCHDOG_EXPIRED) {
        return PLATFORM_RESET_WATCHDOG;
    }
    if (reason & (WATCHDOG_REASON_FORCE_BITS | WATCHDOG_REASON_TIMER_BITS)) {
        return PLATFORM_RESET_SOFTWARE;
    }
    if (chip & POWMAN_CHIP_RESET_HAD_POR_BITS) {
        return PLATFORM_RESET_POWER_ON;
    }
    if (chip & POWMAN_CHIP_RESET_HAD_BOR_BITS) {
        return PLATFORM_RESET_BROWN_OUT;
    }
    if (chip & POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS) {
        return PLATFORM_RESET_PIN;
    }
    return PLATFORM_RESET_UNKNOWN;
}

/*
 * Resets the chip through the watchdog, as SYSRESETREQ resets the core only (page 170)
 */
void platform_reset(
    void)
{
    __disable_irq();

    platform_watchdog_stop();
    hw_set_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_TRIGGER_BITS);

    for (;;) {
    }
}

bool platform_has_bootloader(
    void)
{
    return false;
}

void platform_reset_bootloader(
    void)
{
    platform_reset();
}
