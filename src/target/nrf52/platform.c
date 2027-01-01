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

#include "nrf.h"

#include "target/cortex_m/stack_guard.h"

/* All pages are of the nRF52840 Product Specification v1.7 */

/* The crystal oscillator is the source of HFCLK, and HFCLK runs (5.4.3.17, page 96) */
#define PLATFORM_HFXO_RUNNING                                       \
    ((CLOCK_HFCLKSTAT_STATE_Running << CLOCK_HFCLKSTAT_STATE_Pos) | \
     (CLOCK_HFCLKSTAT_SRC_Xtal << CLOCK_HFCLKSTAT_SRC_Pos))
#define PLATFORM_HFXO_MASK (CLOCK_HFCLKSTAT_STATE_Msk | CLOCK_HFCLKSTAT_SRC_Msk)

/* (CRV + 1) / 32768 s (6.36, page 572): 0.5 s */
#define PLATFORM_WATCHDOG_RELOAD (32768 / 2 - 1)

/* In GPREGRET, 8 bits that a software reset keeps (5.3.6.8, page 73) */
#define PLATFORM_WATCHDOG_MARKER UINT32_C(0xd6)

static platform_reset_cause_t platform_reset_cause;

/*
 * No flag is set after a power-on or a brown-out, and the chip does not tell the two apart (5.3.7.11, page 78). The
 * other flags are wake-ups from System OFF, which the firmware does not use, and the lock-up of the CPU.
 */
static platform_reset_cause_t platform_reset_cause_decode(
    uint32_t resetreas)
{
    if (resetreas == 0) {
        return PLATFORM_RESET_POWER_ON;
    }
    if (resetreas & POWER_RESETREAS_DOG_Msk) {
        return PLATFORM_RESET_WATCHDOG;
    }
    if (resetreas & POWER_RESETREAS_SREQ_Msk) {
        return PLATFORM_RESET_SOFTWARE;
    }
    if (resetreas & POWER_RESETREAS_RESETPIN_Msk) {
        return PLATFORM_RESET_PIN;
    }
    return PLATFORM_RESET_UNKNOWN;
}

void platform_init(
    void)
{
    uint32_t resetreas = NRF_POWER->RESETREAS;

    /* Don't use priority grouping... */
    NVIC_SetPriorityGrouping(0);

    /* Before the interrupts, which use the main stack */
    stack_guard_enable();

    /* A 1 clears a flag; without the clear, the flags of several resets add up */
    platform_reset_cause = platform_reset_cause_decode(resetreas);
    NRF_POWER->RESETREAS = resetreas;

    /* A reset by the watchdog stays the cause until a power cycle or a reset by the pin */
    switch (platform_reset_cause) {
    case PLATFORM_RESET_WATCHDOG:
        NRF_POWER->GPREGRET = PLATFORM_WATCHDOG_MARKER;
        break;
    case PLATFORM_RESET_POWER_ON:
    case PLATFORM_RESET_PIN:
        NRF_POWER->GPREGRET = 0;
        break;
    default:
        if (NRF_POWER->GPREGRET == PLATFORM_WATCHDOG_MARKER) {
            platform_reset_cause = PLATFORM_RESET_WATCHDOG;
        }
        break;
    }

    /* Flash has wait states, and the cache is off after a reset (4.3.8, page 26; 4.3.9.11, pages 29-30) */
    NRF_NVMC->ICACHECNF = NVMC_ICACHECNF_CACHEEN_Enabled << NVMC_ICACHECNF_CACHEEN_Pos;

    /*
     * The core starts on the internal oscillator. USB, the baud rates of the UART and the system time need the crystal,
     * so nothing stops it again (usb/nrfx_clock.h).
     */
    NRF_CLOCK->TASKS_HFCLKSTART = 1;
    while ((NRF_CLOCK->HFCLKSTAT & PLATFORM_HFXO_MASK) != PLATFORM_HFXO_RUNNING) {
    }
}

/*
 * Starts the watchdog, which resets the chip without an interrupt: one would come 61 us before a reset that always
 * follows (6.36.3, page 573). It starts the 32.768 kHz RC oscillator itself (page 573).
 *
 * A software reset leaves it running, with its configuration locked (5.3.6.8, page 73). The time since the last feed
 * then includes the start, which takes some milliseconds.
 */
void platform_post_init(
    void)
{
    if (NRF_WDT->RUNSTATUS == 0) {
        NRF_WDT->CONFIG = (WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos) |
                          (WDT_CONFIG_HALT_Pause << WDT_CONFIG_HALT_Pos);
        NRF_WDT->CRV = PLATFORM_WATCHDOG_RELOAD;
        NRF_WDT->TASKS_START = 1;
    }
}

/* RR[0] is the only register that is enabled after a reset (6.36.4.8, page 576) */
void platform_watchdog_feed(
    void)
{
    NRF_WDT->RR[0] = WDT_RR_RR_Reload;
}

/**
 * Get a random number
 *
 * Does not have to be thread safe. The generator runs only during the call: about 0.6 ms, from 128 us of start and
 * 120 us per byte with bias correction, which are typical values without an upper limit (6.21.4.1, page 367).
 */
uint32_t platform_random_get(
    void)
{
    uint32_t value = 0;

    /* A byte generated before the last stop is discarded */
    NRF_RNG->EVENTS_VALRDY = 0;
    NRF_RNG->CONFIG = RNG_CONFIG_DERCEN_Enabled << RNG_CONFIG_DERCEN_Pos;
    NRF_RNG->TASKS_START = 1;

    for (uint32_t i = 0; i < sizeof(value); i++) {
        while (NRF_RNG->EVENTS_VALRDY == 0) {
        }
        /*
         * The read before the clear: a byte that arrives in between is lost. In the other order it would be read here
         * and once more in the next round.
         */
        value = (value << 8) | NRF_RNG->VALUE;
        NRF_RNG->EVENTS_VALRDY = 0;
    }

    NRF_RNG->TASKS_STOP = 1;
    return value;
}

uint8_t platform_get_chip_id(
    const uint8_t **id)
{
    /* The 64-bit device identifier, in address order (4.4.1.3, page 33) */
    *id = (const uint8_t *) NRF_FICR->DEVICEID;
    return sizeof(NRF_FICR->DEVICEID);
}

platform_reset_cause_t platform_get_reset_cause(
    void)
{
    return platform_reset_cause;
}

void platform_reset(
    void)
{
    /* The watchdog runs on over the reset: its full time for the next start */
    platform_watchdog_feed();
    NVIC_SystemReset();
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
