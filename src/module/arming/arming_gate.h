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

#include "core/model_time.h"

#include <stdbool.h>

/*
 * The states of a gate. A memory error must not arm: two states, and a state and 0 or 0xffffffff, differ in 16 bits or
 * more. No state but blocked is a small number, a repeated byte or half-word, or an address of the RAM or the flash.
 */
typedef enum arming_gate_state_e {
    /* The start: both switches have to be off once. Every value that is no state counts as this one */
    ARMING_GATE_BLOCKED = 0,
    ARMING_GATE_READY = 0x67a6c274,
    ARMING_GATE_PRE_ARMED = 0x70acfc0e,
    ARMING_GATE_ARMED = 0x764c13da
} arming_gate_state_t;

/* The inputs in a run. True is good for each one */
typedef struct arming_gate_inputs_s {
    bool pre_arm;
    bool arm;
    /* Allows to arm; without effect once armed */
    bool arm_criteria;
    /* False disarms and blocks in every state */
    bool run_criteria;
} arming_gate_inputs_t;

/**
 * Returns the state after a run
 *
 * pre_arm and arm that turn true in the same run do not arm, as on a transmitter that is switched on with both switches
 * in the on position. An arm that is refused, also by arm_criteria, blocks: a criterion that turns true later does not
 * start a motor.
 */
arming_gate_state_t arming_gate_next(
    arming_gate_state_t state,
    arming_gate_inputs_t in);

/**
 * Returns true if the schedule of the gate has stood still for as long as a permit lives, so the gate has to block
 *
 * @param last_run time of the last run
 */
bool arming_gate_is_late(
    model_time_t last_run,
    model_time_t now);
