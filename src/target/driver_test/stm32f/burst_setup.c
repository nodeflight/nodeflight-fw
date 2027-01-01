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

#include "target/driver_test/burst_setup.h"

#include "target/stm32f/backup.h"

/*
 * In backup registers that the firmware leaves free, see target/stm32f/backup.h. The marker is written last and cleared
 * first, so a setup is complete
 */
#define BURST_SETUP_MODE        (&RTC->BKP13R)
#define BURST_SETUP_RATE        (&RTC->BKP14R)
#define BURST_SETUP_PULSES      (&RTC->BKP15R)
#define BURST_SETUP_VALID       (&RTC->BKP16R)
#define BURST_SETUP_VALID_VALUE UINT32_C(0x6b1e92d5)

int burst_setup_store(
    const burst_setup_t *setup)
{
    backup_set(BURST_SETUP_MODE, setup->mode);
    backup_set(BURST_SETUP_RATE, setup->rate);
    backup_set(BURST_SETUP_PULSES, setup->pulses);
    backup_set(BURST_SETUP_VALID, BURST_SETUP_VALID_VALUE);
    return 0;
}

bool burst_setup_take(
    burst_setup_t *setup)
{
    if (backup_get(BURST_SETUP_VALID) != BURST_SETUP_VALID_VALUE) {
        return false;
    }
    backup_set(BURST_SETUP_VALID, 0);
    *setup = (burst_setup_t) {
        .mode = (if_pwm_mode_t) backup_get(BURST_SETUP_MODE),
        .rate = backup_get(BURST_SETUP_RATE),
        .pulses = (uint16_t) backup_get(BURST_SETUP_PULSES),
    };
    return true;
}
