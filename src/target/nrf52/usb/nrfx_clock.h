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

#pragma once

/*
 * The clock functions that the driver of TinyUSB, dcd_nrf5x.c, calls, in place of the header of the same name of nrfx.
 * The driver gives their names and arguments.
 *
 * The driver starts the crystal oscillator with the cable and stops it at the removal. Here the oscillator belongs to
 * platform_init(), which leaves it running: the system time and the UART run from it as well. The driver therefore
 * always finds it running and never starts it, and its request to stop is ignored.
 */

#include "nrf.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    NRF_CLOCK_DOMAIN_HFCLK
} nrf_clock_domain_t;

typedef enum {
    NRF_CLOCK_EVENT_HFCLKSTARTED
} nrf_clock_event_t;

typedef enum {
    NRF_CLOCK_TASK_HFCLKSTART,
    NRF_CLOCK_TASK_HFCLKSTOP
} nrf_clock_task_t;

/* USB needs the crystal: HFCLK on the internal oscillator counts as not running */
static inline bool nrf_clock_is_running(
    const NRF_CLOCK_Type *clock,
    nrf_clock_domain_t domain,
    void *source)
{
    const uint32_t mask = CLOCK_HFCLKSTAT_STATE_Msk | CLOCK_HFCLKSTAT_SRC_Msk;

    (void) domain;
    (void) source;
    return (clock->HFCLKSTAT & mask) == mask;
}

static inline void nrf_clock_event_clear(
    NRF_CLOCK_Type *clock,
    nrf_clock_event_t event)
{
    (void) clock;
    (void) event;
}

static inline void nrf_clock_task_trigger(
    NRF_CLOCK_Type *clock,
    nrf_clock_task_t task)
{
    (void) clock;
    (void) task;
}
