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

/*
 * The functions of the Pico SDK that the RP2350 driver of TinyUSB calls. The SDK sources of them bring a vector table
 * in RAM, the claiming of spin locks, and stdio. Also the hook of assert(), which the driver uses: that of the C
 * library prints to stderr, which does not exist here.
 */

/* Not RP2350.h of CMSIS: it includes arm_acle.h, whose __dmb() and others conflict with those of hardware/sync.h */
#include "hardware/irq.h"
#include "hardware/structs/nvic.h"
#include "pico/critical_section.h"

#include <assert.h>

/*
 * The lock of the critical sections, a byte in SRAM taken with exclusive accesses: PICO_USE_SW_SPIN_LOCKS of
 * hardware/sync/spin_lock.h, as writes to the SIO spin locks alias (RP2350-E2, datasheet appendix E, page 1365). One
 * lock serves every section: with one core, the masked interrupts already exclude every contender. Sections do not
 * nest.
 */
static spin_lock_t sdk_port_lock;

/*
 * The vector table is constant, and USBCTRL_IRQ_Handler() of usb_port.c calls the driver through tusb_int_handler().
 * The driver registers the same function here, which would run it twice.
 */
void irq_add_shared_handler(
    uint num,
    irq_handler_t handler,
    uint8_t order_priority)
{
    (void) num;
    (void) handler;
    (void) order_priority;
}

void irq_remove_handler(
    uint num,
    irq_handler_t handler)
{
    (void) num;
    (void) handler;
}

void irq_set_enabled(
    uint num,
    bool enabled)
{
    const uint32_t mask = UINT32_C(1) << (num % 32);

    if (enabled) {
        nvic_hw->iser[num / 32] = mask;
    } else {
        nvic_hw->icer[num / 32] = mask;
        /* The interrupt is not taken after the return, as with NVIC_DisableIRQ() */
        __dsb();
        __isb();
    }
}

void critical_section_init(
    critical_section_t *crit_sec)
{
    crit_sec->spin_lock = &sdk_port_lock;
}

void panic(
    const char *fmt,
    ...)
{
    (void) fmt;

    for (;;) {
        asm("bkpt 255");
    }
}

void __assert_func(
    const char *file,
    int line,
    const char *func,
    const char *expr)
{
    (void) file;
    (void) line;
    (void) func;
    (void) expr;

    for (;;) {
        asm("bkpt 255");
    }
}
