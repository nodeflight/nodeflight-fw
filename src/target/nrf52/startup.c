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
 * Startup of the image: the vector table and the reset handler. The core loads the stack pointer and the address of the
 * reset handler from the table at address 0, the start of the flash.
 */

#include "nrf.h"

#include <stdint.h>

/* From the linker script */
extern const uint32_t _sidata[];
extern uint32_t _sdata[];
extern uint32_t _edata[];
extern uint32_t _sbss[];
extern uint32_t _ebss[];
extern uint32_t _estack[];

typedef void (*startup_handler_t)(void);

/* Exceptions 1 to 15 and the interrupts */
#define STARTUP_NUM_IRQS     48
#define STARTUP_NUM_HANDLERS (15 + STARTUP_NUM_IRQS)

/* Index of an IRQn_Type in the handlers: exception 1, the reset, is IRQn -15 */
#define STARTUP_INDEX(irqn) ((irqn) + 15)

typedef struct startup_vectors_s {
    uint32_t *initial_sp;
    startup_handler_t handlers[STARTUP_NUM_HANDLERS];
} startup_vectors_t;

_Static_assert(
    SPIM3_IRQn == STARTUP_NUM_IRQS - 1,
    "Vector table does not match the interrupts");

int main(void);

void Reset_Handler(void);
void HardFault_Handler(void);

/* An unexpected interrupt halts as a fault does. The stack pointer and LR have to stay as the exception set them */
__attribute__((naked)) void Default_Handler(
    void)
{
    asm volatile("b.w HardFault_Handler");
}

/* A handler that is defined nowhere else is Default_Handler */
#define STARTUP_WEAK(name) void name(void) __attribute__((weak, alias("Default_Handler")))

STARTUP_WEAK(NMI_Handler);
STARTUP_WEAK(MemManage_Handler);
STARTUP_WEAK(BusFault_Handler);
STARTUP_WEAK(UsageFault_Handler);
STARTUP_WEAK(SVC_Handler);
STARTUP_WEAK(DebugMon_Handler);
STARTUP_WEAK(PendSV_Handler);
STARTUP_WEAK(SysTick_Handler);
STARTUP_WEAK(CLOCK_POWER_IRQHandler);
STARTUP_WEAK(RADIO_IRQHandler);
STARTUP_WEAK(UART0_UARTE0_IRQHandler);
STARTUP_WEAK(SPI0_SPIM0_SPIS0_TWI0_TWIM0_TWIS0_IRQHandler);
STARTUP_WEAK(SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQHandler);
STARTUP_WEAK(NFCT_IRQHandler);
STARTUP_WEAK(GPIOTE_IRQHandler);
STARTUP_WEAK(SAADC_IRQHandler);
STARTUP_WEAK(TIMER0_IRQHandler);
STARTUP_WEAK(TIMER1_IRQHandler);
STARTUP_WEAK(TIMER2_IRQHandler);
STARTUP_WEAK(RTC0_IRQHandler);
STARTUP_WEAK(TEMP_IRQHandler);
STARTUP_WEAK(RNG_IRQHandler);
STARTUP_WEAK(ECB_IRQHandler);
STARTUP_WEAK(AAR_CCM_IRQHandler);
STARTUP_WEAK(WDT_IRQHandler);
STARTUP_WEAK(RTC1_IRQHandler);
STARTUP_WEAK(QDEC_IRQHandler);
STARTUP_WEAK(COMP_LPCOMP_IRQHandler);
STARTUP_WEAK(EGU0_SWI0_IRQHandler);
STARTUP_WEAK(EGU1_SWI1_IRQHandler);
STARTUP_WEAK(EGU2_SWI2_IRQHandler);
STARTUP_WEAK(EGU3_SWI3_IRQHandler);
STARTUP_WEAK(EGU4_SWI4_IRQHandler);
STARTUP_WEAK(EGU5_SWI5_IRQHandler);
STARTUP_WEAK(TIMER3_IRQHandler);
STARTUP_WEAK(TIMER4_IRQHandler);
STARTUP_WEAK(PWM0_IRQHandler);
STARTUP_WEAK(PDM_IRQHandler);
STARTUP_WEAK(MWU_IRQHandler);
STARTUP_WEAK(PWM1_IRQHandler);
STARTUP_WEAK(PWM2_IRQHandler);
STARTUP_WEAK(SPI2_SPIM2_SPIS2_IRQHandler);
STARTUP_WEAK(RTC2_IRQHandler);
STARTUP_WEAK(I2S_IRQHandler);
STARTUP_WEAK(FPU_IRQHandler);
STARTUP_WEAK(USBD_IRQHandler);
STARTUP_WEAK(UARTE1_IRQHandler);
STARTUP_WEAK(QSPI_IRQHandler);
STARTUP_WEAK(CRYPTOCELL_IRQHandler);
STARTUP_WEAK(PWM3_IRQHandler);
STARTUP_WEAK(SPIM3_IRQHandler);

/* The interrupt number is the ID of the peripheral (nRF52840 PS v1.7, 6.1.8, page 104). Reserved vectors are 0 */
__attribute__((section(".isr_vector"), used)) static const startup_vectors_t startup_vectors = {
    .initial_sp = _estack,
    .handlers =
        {
            [STARTUP_INDEX(Reset_IRQn)] = Reset_Handler,
            [STARTUP_INDEX(NonMaskableInt_IRQn)] = NMI_Handler,
            [STARTUP_INDEX(HardFault_IRQn)] = HardFault_Handler,
            [STARTUP_INDEX(MemoryManagement_IRQn)] = MemManage_Handler,
            [STARTUP_INDEX(BusFault_IRQn)] = BusFault_Handler,
            [STARTUP_INDEX(UsageFault_IRQn)] = UsageFault_Handler,
            [STARTUP_INDEX(SVCall_IRQn)] = SVC_Handler,
            [STARTUP_INDEX(DebugMonitor_IRQn)] = DebugMon_Handler,
            [STARTUP_INDEX(PendSV_IRQn)] = PendSV_Handler,
            [STARTUP_INDEX(SysTick_IRQn)] = SysTick_Handler,
            [STARTUP_INDEX(CLOCK_POWER_IRQn)] = CLOCK_POWER_IRQHandler,
            [STARTUP_INDEX(RADIO_IRQn)] = RADIO_IRQHandler,
            [STARTUP_INDEX(UART0_UARTE0_IRQn)] = UART0_UARTE0_IRQHandler,
            [STARTUP_INDEX(SPI0_SPIM0_SPIS0_TWI0_TWIM0_TWIS0_IRQn)] = SPI0_SPIM0_SPIS0_TWI0_TWIM0_TWIS0_IRQHandler,
            [STARTUP_INDEX(SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQn)] = SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQHandler,
            [STARTUP_INDEX(NFCT_IRQn)] = NFCT_IRQHandler,
            [STARTUP_INDEX(GPIOTE_IRQn)] = GPIOTE_IRQHandler,
            [STARTUP_INDEX(SAADC_IRQn)] = SAADC_IRQHandler,
            [STARTUP_INDEX(TIMER0_IRQn)] = TIMER0_IRQHandler,
            [STARTUP_INDEX(TIMER1_IRQn)] = TIMER1_IRQHandler,
            [STARTUP_INDEX(TIMER2_IRQn)] = TIMER2_IRQHandler,
            [STARTUP_INDEX(RTC0_IRQn)] = RTC0_IRQHandler,
            [STARTUP_INDEX(TEMP_IRQn)] = TEMP_IRQHandler,
            [STARTUP_INDEX(RNG_IRQn)] = RNG_IRQHandler,
            [STARTUP_INDEX(ECB_IRQn)] = ECB_IRQHandler,
            [STARTUP_INDEX(AAR_CCM_IRQn)] = AAR_CCM_IRQHandler,
            [STARTUP_INDEX(WDT_IRQn)] = WDT_IRQHandler,
            [STARTUP_INDEX(RTC1_IRQn)] = RTC1_IRQHandler,
            [STARTUP_INDEX(QDEC_IRQn)] = QDEC_IRQHandler,
            [STARTUP_INDEX(COMP_LPCOMP_IRQn)] = COMP_LPCOMP_IRQHandler,
            [STARTUP_INDEX(EGU0_SWI0_IRQn)] = EGU0_SWI0_IRQHandler,
            [STARTUP_INDEX(EGU1_SWI1_IRQn)] = EGU1_SWI1_IRQHandler,
            [STARTUP_INDEX(EGU2_SWI2_IRQn)] = EGU2_SWI2_IRQHandler,
            [STARTUP_INDEX(EGU3_SWI3_IRQn)] = EGU3_SWI3_IRQHandler,
            [STARTUP_INDEX(EGU4_SWI4_IRQn)] = EGU4_SWI4_IRQHandler,
            [STARTUP_INDEX(EGU5_SWI5_IRQn)] = EGU5_SWI5_IRQHandler,
            [STARTUP_INDEX(TIMER3_IRQn)] = TIMER3_IRQHandler,
            [STARTUP_INDEX(TIMER4_IRQn)] = TIMER4_IRQHandler,
            [STARTUP_INDEX(PWM0_IRQn)] = PWM0_IRQHandler,
            [STARTUP_INDEX(PDM_IRQn)] = PDM_IRQHandler,
            [STARTUP_INDEX(MWU_IRQn)] = MWU_IRQHandler,
            [STARTUP_INDEX(PWM1_IRQn)] = PWM1_IRQHandler,
            [STARTUP_INDEX(PWM2_IRQn)] = PWM2_IRQHandler,
            [STARTUP_INDEX(SPI2_SPIM2_SPIS2_IRQn)] = SPI2_SPIM2_SPIS2_IRQHandler,
            [STARTUP_INDEX(RTC2_IRQn)] = RTC2_IRQHandler,
            [STARTUP_INDEX(I2S_IRQn)] = I2S_IRQHandler,
            [STARTUP_INDEX(FPU_IRQn)] = FPU_IRQHandler,
            [STARTUP_INDEX(USBD_IRQn)] = USBD_IRQHandler,
            [STARTUP_INDEX(UARTE1_IRQn)] = UARTE1_IRQHandler,
            [STARTUP_INDEX(QSPI_IRQn)] = QSPI_IRQHandler,
            [STARTUP_INDEX(CRYPTOCELL_IRQn)] = CRYPTOCELL_IRQHandler,
            [STARTUP_INDEX(PWM3_IRQn)] = PWM3_IRQHandler,
            [STARTUP_INDEX(SPIM3_IRQn)] = SPIM3_IRQHandler,
        },
};

/*
 * SystemInit() enables the FPU, so this function uses no floating point. It comes after .data and .bss, as code of the
 * vendor that may use variables: SystemCoreClock is one in .data, with the constant 64 MHz.
 */
__attribute__((noreturn)) void Reset_Handler(
    void)
{
    const uint32_t *src = _sidata;
    uint32_t *dst;

    for (dst = _sdata; dst < _edata; dst++) {
        *dst = *src++;
    }
    for (dst = _sbss; dst < _ebss; dst++) {
        *dst = 0;
    }

    SystemInit();
    main();
    for (;;) {
    }
}
