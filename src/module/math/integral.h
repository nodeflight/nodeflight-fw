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
 * The sum of an integrator, without the loss of small steps.
 *
 * A float has 24 bits: a sum of 0.4 changes in steps of 3e-8. The FPU rounds each addition to such a step, so a step of
 * the integrator below half of it changes nothing, however often it repeats. The faster the schedule, the smaller the
 * steps: a slow control loop at 1 kHz stops to integrate while its error is still there.
 *
 * So the sum has a second float, which keeps what the rounding took, and the next step adds it. Together they have
 * about 48 bits.
 *
 * A double would have 53, but the FPU of most chips here (Cortex-M4F, and the M7 of the STM32F722 to F746) calculates
 * in float only. There, each addition, compare and conversion of a double calls a library function, which takes many
 * times as long as an instruction, and a time that depends on the values. The second float costs a few instructions of
 * the FPU, and always the same time.
 */

#pragma once

typedef struct integral_s integral_t;

struct integral_s {
    float sum;
    /* What the rounding took from the sum, at most half of its last digit */
    float lost;
};

/**
 * Sets the sum to a value, with nothing lost
 */
void integral_set(
    integral_t *integral,
    float value);

/**
 * Adds a step to the sum
 *
 * A step that is not finite, or that makes the sum overflow, gives a sum that is not finite, as an addition of float
 * does. A caller that skips such a step adds to a copy.
 */
void integral_add(
    integral_t *integral,
    float step);
