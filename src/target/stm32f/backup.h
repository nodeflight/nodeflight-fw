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

#include "stm32.h"

#include <stdint.h>

/*
 * The backup registers of the RTC. They keep their values over a system reset, and without VDD while VBAT has a supply
 * (RM0385 rev 9, 5.1.3, page 134, and page 917). Other firmware uses the first ones, and the values survive a change of
 * the firmware, so the firmware takes the last ones, and a value is valid only if it is a marker.
 *
 * Both functions enable the bus clocks that the access needs, and restore them: they also run before platform_init()
 * has enabled all clocks.
 */

/* The start after a reset by the watchdog loads nothing (reset_cause.c) */
#define BACKUP_WATCHDOG (&RTC->BKP17R)
/* The next start enters the boot loader (bootloader.c) */
#define BACKUP_BOOTLOADER (&RTC->BKP19R)

uint32_t backup_get(const volatile uint32_t *reg);

/**
 * Writes a backup register, complete at the return: a reset can follow at once
 */
void backup_set(
    volatile uint32_t *reg,
    uint32_t value);
