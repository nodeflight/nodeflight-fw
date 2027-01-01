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

#include <stdbool.h>
#include <stdint.h>

/* Largest unique ID of a chip, in bytes */
#define PLATFORM_CHIP_ID_MAX 32

/* The values are those of NFCP STATE GET_HEALTH */
typedef enum platform_reset_cause_e {
    /* None of the others, or the platform does not tell */
    PLATFORM_RESET_UNKNOWN = 0,
    PLATFORM_RESET_POWER_ON = 1,
    PLATFORM_RESET_BROWN_OUT = 2,
    PLATFORM_RESET_PIN = 3,
    PLATFORM_RESET_SOFTWARE = 4,
    PLATFORM_RESET_WATCHDOG = 5
} platform_reset_cause_t;

/**
 * Initialize platform
 *
 * Executed after process storage is set up, but prior to scheduling
 */
void platform_init(void);

/**
 * Finish the platform in the main task, right after the log starts
 *
 * Starts the watchdog, whose feeding task runs already. May register log handlers
 */
void platform_post_init(void);

/**
 * Restarts the time of the watchdog, about 0.5 s
 *
 * Without a call for that time, the platform halts as after a fault, or resets the chip. Only for the task "sys
 * watchdog" (core/main.c) and the halt after a fault: a feed from any other place hides an endless loop.
 *
 * No code may stall the core for milliseconds: the interrupt that extends the time on an STM32 would not run, and the
 * chip resets 38 ms after the last feed. An erase of the flash that the core runs from takes longer, so the firmware
 * neither erases nor writes it.
 */
void platform_watchdog_feed(void);

/**
 * Get a random number
 *
 * Does not have to be thread safe
 */
uint32_t platform_random_get(void);

/**
 * Returns the length of the unique ID of the chip, at most PLATFORM_CHIP_ID_MAX, and points id at it
 *
 * 0 on a platform without one, with id still valid for memcpy() of 0 bytes.
 */
uint8_t platform_get_chip_id(const uint8_t **id);

/**
 * Returns the cause of the reset before this start, after platform_init()
 *
 * PLATFORM_RESET_WATCHDOG stays the cause over later software resets, until a power cycle or a reset by the pin.
 */
platform_reset_cause_t platform_get_reset_cause(void);

/**
 * Restarts the device as after power-on: the configuration loads again
 */
__attribute__((noreturn)) void platform_reset(void);

/**
 * Returns whether platform_reset_bootloader() reaches a boot loader
 */
bool platform_has_bootloader(void);

/**
 * Restarts the device in the boot loader of its chip, which writes a new firmware
 *
 * Only while platform_has_bootloader(); without one, the device restarts as with platform_reset().
 */
__attribute__((noreturn)) void platform_reset_bootloader(void);
