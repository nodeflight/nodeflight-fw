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
 * Startup of the image: the vector table, the image definition for the bootrom, and the reset handler.
 *
 * Reset enters the bootrom, which takes the chip out of reset, sets up the flash for execution in place, searches the
 * first 4 kB of the flash for an image definition, and enters the image through the vector table at its start
 * (datasheet 5.2.2, pages 337-340, and 5.9.3.3, page 385). The reset handler relies on the flash and the SRAM being
 * accessible, and on the Secure state in privileged Thread mode. It sets VTOR, MSP, MSPLIM and CONTROL itself, as a
 * debugger may start at the entry point of the ELF file instead. Core 1 stays asleep in the bootrom.
 */

#include "RP2350.h"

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
#define STARTUP_NUM_IRQS     52
#define STARTUP_NUM_HANDLERS (15 + STARTUP_NUM_IRQS)

/* Index of an IRQn_Type in the handlers: exception 1, the reset, is IRQn -15 */
#define STARTUP_INDEX(irqn) ((irqn) + 15)

typedef struct startup_vectors_s {
    uint32_t *initial_sp;
    startup_handler_t handlers[STARTUP_NUM_HANDLERS];
} startup_vectors_t;

_Static_assert(
    SPARE_IRQ_5_IRQn == STARTUP_NUM_IRQS - 1,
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
STARTUP_WEAK(SecureFault_Handler);
STARTUP_WEAK(SVC_Handler);
STARTUP_WEAK(DebugMon_Handler);
STARTUP_WEAK(PendSV_Handler);
STARTUP_WEAK(SysTick_Handler);
STARTUP_WEAK(TIMER0_IRQ_0_Handler);
STARTUP_WEAK(TIMER0_IRQ_1_Handler);
STARTUP_WEAK(TIMER0_IRQ_2_Handler);
STARTUP_WEAK(TIMER0_IRQ_3_Handler);
STARTUP_WEAK(TIMER1_IRQ_0_Handler);
STARTUP_WEAK(TIMER1_IRQ_1_Handler);
STARTUP_WEAK(TIMER1_IRQ_2_Handler);
STARTUP_WEAK(TIMER1_IRQ_3_Handler);
STARTUP_WEAK(PWM_IRQ_WRAP_0_Handler);
STARTUP_WEAK(PWM_IRQ_WRAP_1_Handler);
STARTUP_WEAK(DMA_IRQ_0_Handler);
STARTUP_WEAK(DMA_IRQ_1_Handler);
STARTUP_WEAK(DMA_IRQ_2_Handler);
STARTUP_WEAK(DMA_IRQ_3_Handler);
STARTUP_WEAK(USBCTRL_IRQ_Handler);
STARTUP_WEAK(PIO0_IRQ_0_Handler);
STARTUP_WEAK(PIO0_IRQ_1_Handler);
STARTUP_WEAK(PIO1_IRQ_0_Handler);
STARTUP_WEAK(PIO1_IRQ_1_Handler);
STARTUP_WEAK(PIO2_IRQ_0_Handler);
STARTUP_WEAK(PIO2_IRQ_1_Handler);
STARTUP_WEAK(IO_IRQ_BANK0_Handler);
STARTUP_WEAK(IO_IRQ_BANK0_NS_Handler);
STARTUP_WEAK(IO_IRQ_QSPI_Handler);
STARTUP_WEAK(IO_IRQ_QSPI_NS_Handler);
STARTUP_WEAK(SIO_IRQ_FIFO_Handler);
STARTUP_WEAK(SIO_IRQ_BELL_Handler);
STARTUP_WEAK(SIO_IRQ_FIFO_NS_Handler);
STARTUP_WEAK(SIO_IRQ_BELL_NS_Handler);
STARTUP_WEAK(SIO_IRQ_MTIMECMP_Handler);
STARTUP_WEAK(CLOCKS_IRQ_Handler);
STARTUP_WEAK(SPI0_IRQ_Handler);
STARTUP_WEAK(SPI1_IRQ_Handler);
STARTUP_WEAK(UART0_IRQ_Handler);
STARTUP_WEAK(UART1_IRQ_Handler);
STARTUP_WEAK(ADC_IRQ_FIFO_Handler);
STARTUP_WEAK(I2C0_IRQ_Handler);
STARTUP_WEAK(I2C1_IRQ_Handler);
STARTUP_WEAK(OTP_IRQ_Handler);
STARTUP_WEAK(TRNG_IRQ_Handler);
STARTUP_WEAK(PROC0_IRQ_CTI_Handler);
STARTUP_WEAK(PROC1_IRQ_CTI_Handler);
STARTUP_WEAK(PLL_SYS_IRQ_Handler);
STARTUP_WEAK(PLL_USB_IRQ_Handler);
STARTUP_WEAK(POWMAN_IRQ_POW_Handler);
STARTUP_WEAK(POWMAN_IRQ_TIMER_Handler);
STARTUP_WEAK(SPARE_IRQ_0_Handler);
STARTUP_WEAK(SPARE_IRQ_1_Handler);
STARTUP_WEAK(SPARE_IRQ_2_Handler);
STARTUP_WEAK(SPARE_IRQ_3_Handler);
STARTUP_WEAK(SPARE_IRQ_4_Handler);
STARTUP_WEAK(SPARE_IRQ_5_Handler);

/* The interrupts: datasheet 3.2, table 95, pages 80-81 */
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
            [STARTUP_INDEX(SecureFault_IRQn)] = SecureFault_Handler,
            [STARTUP_INDEX(SVCall_IRQn)] = SVC_Handler,
            [STARTUP_INDEX(DebugMonitor_IRQn)] = DebugMon_Handler,
            [STARTUP_INDEX(PendSV_IRQn)] = PendSV_Handler,
            [STARTUP_INDEX(SysTick_IRQn)] = SysTick_Handler,
            [STARTUP_INDEX(TIMER0_IRQ_0_IRQn)] = TIMER0_IRQ_0_Handler,
            [STARTUP_INDEX(TIMER0_IRQ_1_IRQn)] = TIMER0_IRQ_1_Handler,
            [STARTUP_INDEX(TIMER0_IRQ_2_IRQn)] = TIMER0_IRQ_2_Handler,
            [STARTUP_INDEX(TIMER0_IRQ_3_IRQn)] = TIMER0_IRQ_3_Handler,
            [STARTUP_INDEX(TIMER1_IRQ_0_IRQn)] = TIMER1_IRQ_0_Handler,
            [STARTUP_INDEX(TIMER1_IRQ_1_IRQn)] = TIMER1_IRQ_1_Handler,
            [STARTUP_INDEX(TIMER1_IRQ_2_IRQn)] = TIMER1_IRQ_2_Handler,
            [STARTUP_INDEX(TIMER1_IRQ_3_IRQn)] = TIMER1_IRQ_3_Handler,
            [STARTUP_INDEX(PWM_IRQ_WRAP_0_IRQn)] = PWM_IRQ_WRAP_0_Handler,
            [STARTUP_INDEX(PWM_IRQ_WRAP_1_IRQn)] = PWM_IRQ_WRAP_1_Handler,
            [STARTUP_INDEX(DMA_IRQ_0_IRQn)] = DMA_IRQ_0_Handler,
            [STARTUP_INDEX(DMA_IRQ_1_IRQn)] = DMA_IRQ_1_Handler,
            [STARTUP_INDEX(DMA_IRQ_2_IRQn)] = DMA_IRQ_2_Handler,
            [STARTUP_INDEX(DMA_IRQ_3_IRQn)] = DMA_IRQ_3_Handler,
            [STARTUP_INDEX(USBCTRL_IRQ_IRQn)] = USBCTRL_IRQ_Handler,
            [STARTUP_INDEX(PIO0_IRQ_0_IRQn)] = PIO0_IRQ_0_Handler,
            [STARTUP_INDEX(PIO0_IRQ_1_IRQn)] = PIO0_IRQ_1_Handler,
            [STARTUP_INDEX(PIO1_IRQ_0_IRQn)] = PIO1_IRQ_0_Handler,
            [STARTUP_INDEX(PIO1_IRQ_1_IRQn)] = PIO1_IRQ_1_Handler,
            [STARTUP_INDEX(PIO2_IRQ_0_IRQn)] = PIO2_IRQ_0_Handler,
            [STARTUP_INDEX(PIO2_IRQ_1_IRQn)] = PIO2_IRQ_1_Handler,
            [STARTUP_INDEX(IO_IRQ_BANK0_IRQn)] = IO_IRQ_BANK0_Handler,
            [STARTUP_INDEX(IO_IRQ_BANK0_NS_IRQn)] = IO_IRQ_BANK0_NS_Handler,
            [STARTUP_INDEX(IO_IRQ_QSPI_IRQn)] = IO_IRQ_QSPI_Handler,
            [STARTUP_INDEX(IO_IRQ_QSPI_NS_IRQn)] = IO_IRQ_QSPI_NS_Handler,
            [STARTUP_INDEX(SIO_IRQ_FIFO_IRQn)] = SIO_IRQ_FIFO_Handler,
            [STARTUP_INDEX(SIO_IRQ_BELL_IRQn)] = SIO_IRQ_BELL_Handler,
            [STARTUP_INDEX(SIO_IRQ_FIFO_NS_IRQn)] = SIO_IRQ_FIFO_NS_Handler,
            [STARTUP_INDEX(SIO_IRQ_BELL_NS_IRQn)] = SIO_IRQ_BELL_NS_Handler,
            [STARTUP_INDEX(SIO_IRQ_MTIMECMP_IRQn)] = SIO_IRQ_MTIMECMP_Handler,
            [STARTUP_INDEX(CLOCKS_IRQ_IRQn)] = CLOCKS_IRQ_Handler,
            [STARTUP_INDEX(SPI0_IRQ_IRQn)] = SPI0_IRQ_Handler,
            [STARTUP_INDEX(SPI1_IRQ_IRQn)] = SPI1_IRQ_Handler,
            [STARTUP_INDEX(UART0_IRQ_IRQn)] = UART0_IRQ_Handler,
            [STARTUP_INDEX(UART1_IRQ_IRQn)] = UART1_IRQ_Handler,
            [STARTUP_INDEX(ADC_IRQ_FIFO_IRQn)] = ADC_IRQ_FIFO_Handler,
            [STARTUP_INDEX(I2C0_IRQ_IRQn)] = I2C0_IRQ_Handler,
            [STARTUP_INDEX(I2C1_IRQ_IRQn)] = I2C1_IRQ_Handler,
            [STARTUP_INDEX(OTP_IRQ_IRQn)] = OTP_IRQ_Handler,
            [STARTUP_INDEX(TRNG_IRQ_IRQn)] = TRNG_IRQ_Handler,
            [STARTUP_INDEX(PROC0_IRQ_CTI_IRQn)] = PROC0_IRQ_CTI_Handler,
            [STARTUP_INDEX(PROC1_IRQ_CTI_IRQn)] = PROC1_IRQ_CTI_Handler,
            [STARTUP_INDEX(PLL_SYS_IRQ_IRQn)] = PLL_SYS_IRQ_Handler,
            [STARTUP_INDEX(PLL_USB_IRQ_IRQn)] = PLL_USB_IRQ_Handler,
            [STARTUP_INDEX(POWMAN_IRQ_POW_IRQn)] = POWMAN_IRQ_POW_Handler,
            [STARTUP_INDEX(POWMAN_IRQ_TIMER_IRQn)] = POWMAN_IRQ_TIMER_Handler,
            [STARTUP_INDEX(SPARE_IRQ_0_IRQn)] = SPARE_IRQ_0_Handler,
            [STARTUP_INDEX(SPARE_IRQ_1_IRQn)] = SPARE_IRQ_1_Handler,
            [STARTUP_INDEX(SPARE_IRQ_2_IRQn)] = SPARE_IRQ_2_Handler,
            [STARTUP_INDEX(SPARE_IRQ_3_IRQn)] = SPARE_IRQ_3_Handler,
            [STARTUP_INDEX(SPARE_IRQ_4_IRQn)] = SPARE_IRQ_4_Handler,
            [STARTUP_INDEX(SPARE_IRQ_5_IRQn)] = SPARE_IRQ_5_Handler,
        },
};

/*
 * The minimum Arm IMAGE_DEF block (datasheet 5.9.5.1, table 503, pages 389-390): a Secure executable for the RP2350,
 * which is its own block loop. Without an item for the vector table or the entry point, the bootrom takes the vector
 * table at the start of the image.
 */
__attribute__((section(".image_def"), used)) static const uint32_t startup_image_def[] = {
    0xffffded3, /* PICOBIN_BLOCK_MARKER_START */
    0x10210142, /* IMAGE_TYPE item, 1 word: executable, Secure, Arm, RP2350 */
    0x000001ff, /* Last item, 1 word before it */
    0x00000000, /* Offset of the next block: this one */
    0xab123579, /* PICOBIN_BLOCK_MARKER_END */
};

/* Not inlined into the naked reset handler, which has no stack frame */
__attribute__((
    noinline,
    noreturn,
    used)) static void
startup_main(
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

    /* .data holds code too */
    __DSB();
    __ISB();

    main();
    for (;;) {
    }
}

/*
 * MSPLIM first: a stack pointer below the limit faults. Any value above the new limit is allowed until then. CONTROL
 * selects MSP and clears the floating point context. CP10 and CP11, the FPU, get full access before C code runs, as the
 * compiler uses FPU registers anywhere.
 */
__attribute__((
    naked,
    noreturn)) void
Reset_Handler(
    void)
{
    asm volatile("ldr r0, =_smain_stack          \n"
                 "msr msplim, r0                 \n"
                 "ldr r0, =_estack               \n"
                 "msr msp, r0                    \n"
                 "movs r0, #0                    \n"
                 "msr control, r0                \n"
                 "isb                            \n"
                 "ldr r1, =%c[vtor]              \n"
                 "ldr r0, =%c[vectors]           \n"
                 "str r0, [r1]                   \n"
                 "ldr r1, =%c[cpacr]             \n"
                 "ldr r0, [r1]                   \n"
                 "orr r0, r0, #(0xf << 20)       \n"
                 "str r0, [r1]                   \n"
                 "dsb                            \n"
                 "isb                            \n"
                 "b %c[entry]                    \n"
                 ".ltorg                         \n"
                 :
                 : [vtor] "i"(SCB_BASE + 0x08),
                   [cpacr] "i"(SCB_BASE + 0x88),
                   [vectors] "i"(&startup_vectors),
                   [entry] "i"(startup_main));
}
