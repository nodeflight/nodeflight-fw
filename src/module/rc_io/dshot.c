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
#include "core/interface_types.h"
#include "core/scheduler.h"
#include "core/link.h"
#include "core/log.h"
#include "module/rc_io/dshot_frame.h"
#include "module/rc_io/dshot_md.h"

#include "integration/rtos.h"

/* Bit times of low line after the bits, so that frames never join */
#define DSHOT_PAUSE_BITS 3
#define DSHOT_BURST_BITS (DSHOT_FRAME_BITS + DSHOT_PAUSE_BITS)

typedef struct dshot_s dshot_t;

typedef enum dshot_state_e {
    /* Not started, or the frame is longer than the period of the schedule: no frames */
    DSHOT_STATE_OFF = 0,
    /* armed has been true in every run: only stop is sent */
    DSHOT_STATE_LOCKED,
    /* armed has been false once: it decides from now on */
    DSHOT_STATE_READY
} dshot_state_t;

struct dshot_s {
    if_pwm_t *pwm;
    uint32_t bit_rate;
    dshot_state_t state;

    const float *throttle;
    const bool *armed;
};

static void dshot_sched_init(
    float period_sec,
    void *storage);

static void dshot_sched_run(void *storage);

int dshot_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    dshot_t *dshot;
    int32_t rate = args[DSHOT_ARG_RATE].const_int;

    if (rate != 300 && rate != 600) {
        cf_error("Rate %ld, need 300 or 600", (long) rate);
        return -1;
    }

    dshot = rtos_malloc(sizeof(dshot_t));
    dshot->pwm = IF_PWM(args[DSHOT_ARG_PWM].iface);
    dshot->bit_rate = rate * 1000;
    dshot->state = DSHOT_STATE_OFF;

    if (dshot->pwm->configure(
            dshot->pwm,
            &(const if_pwm_cf_t) {
                .mode = PWM_MODE_BURST,
                .u.burst =
                    {
                        .frequency_hz = dshot->bit_rate,
                        .pulses_count = DSHOT_BURST_BITS,
                    },
            }) != 0) {
        cf_error("PWM: need pin, DMA, same rate");
        return -1;
    }

    if (lk_request(args[DSHOT_ARG_THROTTLE].name, LK_TYPE_FLOAT, (void **) &dshot->throttle) < 0 ||
        lk_request(args[DSHOT_ARG_ARMED].name, LK_TYPE_BOOL, (void **) &dshot->armed) < 0) {
        return -1;
    }

    sc_register_client(args[DSHOT_ARG_SCHEDULE].sched, dshot_sched_init, dshot_sched_run, dshot);
    return 0;
}

static void dshot_sched_init(
    float period_sec,
    void *storage)
{
    dshot_t *dshot = storage;

    if (period_sec * dshot->bit_rate < DSHOT_BURST_BITS) {
        log_try_println("[dshot error]: Schedule faster than frames, no output");
        return;
    }
    dshot->state = DSHOT_STATE_LOCKED;
}

static void dshot_sched_run(
    void *storage)
{
    dshot_t *dshot = storage;
    bool armed = *dshot->armed;
    uint16_t value = DSHOT_FRAME_STOP;
    uint32_t widths[DSHOT_BURST_BITS];
    int i;

    if (dshot->state == DSHOT_STATE_OFF) {
        return;
    }
    if (!armed) {
        dshot->state = DSHOT_STATE_READY;
    } else if (dshot->state == DSHOT_STATE_READY) {
        value = dshot_frame_throttle(*dshot->throttle);
    }

    dshot_frame_get_widths(dshot_frame_encode(value), widths, dshot->pwm->get_period_ticks(dshot->pwm));
    for (i = DSHOT_FRAME_BITS; i < DSHOT_BURST_BITS; i++) {
        widths[i] = 0;
    }

    /* Two runs closer than a frame, by jitter of the schedule: the later one sends nothing, the next one follows */
    dshot->pwm->send(dshot->pwm, widths);
}
