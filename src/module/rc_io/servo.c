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

#include "core/module.h"
#include "core/peripheral.h"
#include "core/config.h"
#include "core/fault.h"
#include "core/interface_types.h"
#include "core/scheduler.h"
#include "core/link.h"

#include "integration/rtos.h"

#include "core/log.h"
#include "module/rc_io/servo_md.h"

#include <stddef.h>

#define SERVO_FREQUENCY_HZ     50
#define SERVO_PERIOD_MS        (1000 / SERVO_FREQUENCY_HZ)
#define SERVO_PERIOD_TICKS_MIN 20000 /**< steps of 1 us */

typedef struct servo_s servo_t;

struct servo_s {
    sc_client_t client;
    if_pwm_t *if_pwm;

    float ms_ticks;

    /* Value for output buffer, in ticks */
    uint32_t raw_value;

    /* Source value */
    const float *f_value;
};

static void servo_new_values(
    uint32_t *values,
    void *storage);

static void servo_sched_init(
    float period_sec,
    void *storage);

static void servo_sched_run(void *storage);

static void servo_fault(void *storage);

MD_STORAGE(servo, servo_t);

int servo_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    servo_t *servo = storage;
    int status;

    servo->if_pwm = IF_PWM(args[SERVO_ARG_PWM_OUT].iface);

    /* No pulse before the first run: a stage that fails never runs, and an actuator must not move to a value that the
     * configuration does not give */
    servo->raw_value = 0;
    status = servo->if_pwm->configure(
        servo->if_pwm,
        &(const if_pwm_cf_t) {
            .mode = PWM_MODE_CYCLIC,
            .u.cyclic =
                {
                    .frequency_hz = SERVO_FREQUENCY_HZ,
                    .period_ticks_min = SERVO_PERIOD_TICKS_MIN,
                    .pulses_count = 1,
                    .update_values_cb = servo_new_values,
                    .storage = servo,
                },
        });
    if (status != 0) {
        return -1;
    }
    /* The timer would repeat the last pulse after a fault, without end */
    if (fault_register_handler(servo_fault, servo) < 0) {
        return -1;
    }

    servo->ms_ticks = (float) servo->if_pwm->get_period_ticks(servo->if_pwm) / SERVO_PERIOD_MS;

    if (lk_request(args[SERVO_ARG_VALUE].name, LK_TYPE_FLOAT, (const void **) &servo->f_value) < 0) {
        return -1;
    }

    sc_register_client(args[SERVO_ARG_SCHEDULE].sched, &servo->client, servo_sched_init, servo_sched_run, servo);

    return 0;
}

void servo_new_values(
    uint32_t *values,
    void *storage)
{
    servo_t *servo = storage;
    values[0] = servo->raw_value;
}

void servo_sched_init(
    float period_sec,
    void *storage)
{
    servo_t *servo = storage;
    (void) servo;
}

void servo_sched_run(
    void *storage)
{
    servo_t *servo = storage;
    float value = *servo->f_value;

    if (value < -1.0f) {
        value = -1.0f;
    }
    if (value > 1.0f) {
        value = 1.0f;
    }
    /* The conversion truncates: 0.5 rounds to the nearest tick */
    servo->raw_value = (uint32_t) ((1.5f + value / 2.0f) * servo->ms_ticks + 0.5f);
}

/* A servo without pulses gets no command, and an ESC on servo pulses stops its motor */
void servo_fault(
    void *storage)
{
    servo_t *servo = storage;
    servo->if_pwm->hold_low(servo->if_pwm);
}
