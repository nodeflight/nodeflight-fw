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
 * PB15 is also the input of channel 2 of TIM12, which captures both edges (RM0385 rev 9, 24.4.8; RM0431 rev 5, 20.4.8).
 * The configurations of the driver tests use TIM12 for nothing else.
 *
 * The counter starts at 0 and does not wrap around within a measurement. So each time differs from the one before, and
 * the loop only has to read the capture register, which also clears the flag of the capture. An edge that comes while
 * the flag is set sets the overcapture flag, which stays.
 */

#include "target/driver_test/edge_capture.h"

#include "target/stm32f/peripheral/gpio.h"

#include "stm32.h"

#define EDGE_CAPTURE_PORT     GPIOB
#define EDGE_CAPTURE_PIN      LL_GPIO_PIN_15
#define EDGE_CAPTURE_PIN_AF   LL_GPIO_AF_9
#define EDGE_CAPTURE_TIMER    TIM12
#define EDGE_CAPTURE_TICK_MAX UINT16_MAX

int edge_capture_start(
    if_gpio_handle_t input)
{
    const gpio_if_t *gpio = (const gpio_if_t *) if_gpio_get(input);

    if (gpio->port != EDGE_CAPTURE_PORT || gpio->mask != EDGE_CAPTURE_PIN) {
        return -1;
    }

    RCC->APB1RSTR |= RCC_APB1RSTR_TIM12RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM12RST;
    __DSB();
    EDGE_CAPTURE_TIMER->ARR = EDGE_CAPTURE_TICK_MAX;
    LL_TIM_IC_Config(
        EDGE_CAPTURE_TIMER,
        LL_TIM_CHANNEL_CH2,
        LL_TIM_ACTIVEINPUT_DIRECTTI | LL_TIM_ICPSC_DIV1 | LL_TIM_IC_FILTER_FDIV1 | LL_TIM_IC_POLARITY_BOTHEDGE);

    /* The next setup of the input by its driver takes the pin back */
    LL_GPIO_SetAFPin_8_15(EDGE_CAPTURE_PORT, EDGE_CAPTURE_PIN, EDGE_CAPTURE_PIN_AF);
    LL_GPIO_SetPinMode(EDGE_CAPTURE_PORT, EDGE_CAPTURE_PIN, LL_GPIO_MODE_ALTERNATE);

    LL_TIM_CC_EnableChannel(EDGE_CAPTURE_TIMER, LL_TIM_CHANNEL_CH2);
    LL_TIM_EnableCounter(EDGE_CAPTURE_TIMER);
    return 0;
}

edge_capture_result_t edge_capture_take(
    pulse_check_edge_t *edges,
    int32_t count_max,
    uint32_t time_us)
{
    TIM_TypeDef *timer = EDGE_CAPTURE_TIMER;
    uint32_t clock_mhz = stm32_timer_clock_hz(timer) / 1000000;
    uint32_t end = timer->CNT + time_us * clock_mhz;
    /* The register after the reset */
    uint32_t last = 0;
    int32_t count = 0;
    bool lost = end > EDGE_CAPTURE_TICK_MAX;
    uint32_t ticks;
    int32_t i;

    while (!lost && timer->CNT < end) {
        ticks = timer->CCR2;
        if (ticks != last) {
            if (count == count_max) {
                lost = true;
                break;
            }
            edges[count].time_ns = ticks;
            count++;
            last = ticks;
        }
    }
    /* An edge after the last read has its flag set */
    lost = lost || (timer->SR & (TIM_SR_CC2OF | TIM_SR_CC2IF)) != 0;

    for (i = 0; i < count; i++) {
        edges[i].time_ns = edges[i].time_ns * 1000 / clock_mhz;
        edges[i].active = i % 2 == 0;
    }
    return (edge_capture_result_t) {.count = count, .lost = lost};
}
