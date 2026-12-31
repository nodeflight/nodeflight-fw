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
#include "common/output/servo_md.h"

#include <math.h>
#include <stddef.h>

#define SERVO_FREQUENCY_HZ     50
#define SERVO_PERIOD_MS        (1000 / SERVO_FREQUENCY_HZ)
#define SERVO_PERIOD_TICKS_MIN 20000 /**< steps of 1 us */

typedef struct servo_s servo_t;

struct servo_s {
    if_pwm_handle_t if_pwm;

    float ms_ticks;

    /* Source value */
    const float *f_value;
};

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

    /* No pulse before the first run, which sets the width: a stage that fails never runs, and an actuator must not move
     * to a value that the configuration does not give */
    status = if_pwm_configure(
        servo->if_pwm,
        &(const if_pwm_cf_t) {
            .mode = PWM_MODE_CYCLIC,
            .u.cyclic =
                {
                    .frequency_hz = SERVO_FREQUENCY_HZ,
                    .period_ticks_min = SERVO_PERIOD_TICKS_MIN,
                },
        });
    if (status != 0) {
        return -1;
    }
    /* The timer would repeat the last pulse after a fault, without end. The handler gets the driver, which is kernel
     * memory: another module can have overwritten the storage of this one */
    if (fault_register_handler(servo_fault, if_pwm_get(servo->if_pwm)) < 0) {
        return -1;
    }

    servo->ms_ticks = (float) if_pwm_get_period_ticks(servo->if_pwm) / SERVO_PERIOD_MS;

    if (lk_request(args[SERVO_ARG_VALUE].name, LK_TYPE_FLOAT, (const void **) &servo->f_value) < 0) {
        return -1;
    }

    return sc_register_client(args[SERVO_ARG_SCHEDULE].sched, servo_sched_init, servo_sched_run, servo);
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

    /* A NaN has no pulse width, and its conversion to an integer is undefined. The timer repeats the last pulse */
    if (isnan(value)) {
        return;
    }
    if (value < -1.0f) {
        value = -1.0f;
    }
    if (value > 1.0f) {
        value = 1.0f;
    }
    /* The conversion truncates: 0.5 rounds to the nearest tick */
    if_pwm_set_width(servo->if_pwm, (uint32_t) ((1.5f + value / 2.0f) * servo->ms_ticks + 0.5f));
}

/* A servo without pulses gets no command, and an ESC on servo pulses stops its motor */
void servo_fault(
    void *storage)
{
    if_pwm_t *pwm = storage;

    pwm->hold_low(pwm);
}
