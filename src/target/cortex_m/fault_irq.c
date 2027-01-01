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
 * The fault handlers of the core: they run the handlers that the modules have registered (core/fault.h), then halt.
 *
 * A second fault inside HardFault locks the core up, while the timers and their DMA run on (PM0214 rev 10, 2.4.4). So
 * the module handlers do not run inside the exception: it returns to Thread mode, into fault_irq_halt(), with interrupts
 * masked. A fault there is a new HardFault, which enters fault_irq_halt() again for the handlers that are left.
 *
 * Thread mode has to read what the exception has written: a chip whose MPU sets the cache attributes of the RAM keeps the
 * MPU on in HardFault (MPU_CTRL.HFNMIENA).
 *
 * BusFault and UsageFault are not enabled, and `bkpt 255` of a failed assert has no debugger to stop for: all of them
 * escalate to HardFault. With a debugger connected, the core stops at the bkpt instead, and no handler runs.
 *
 * An interrupt without a handler and the NMI branch to HardFault_Handler from Default_Handler (startup of the platform).
 * PRIMASK keeps the interrupt from entering again, although its source stays pending. It does not mask the NMI, whose
 * source must not stay pending: no code enables one, so only software raises it. An NMI inside HardFault leaves that
 * exception active, and a fault in a module handler is a lockup then.
 */

#include "core/fault.h"
#include "core/platform.h"

#include <stddef.h>
#include <stdint.h>

/* Registers of the architecture. The CMSIS header that has them differs between the chips. */
#define FAULT_IRQ_CCR   (*(volatile uint32_t *) 0xE000ED14)
#define FAULT_IRQ_FPCCR (*(volatile uint32_t *) 0xE000EF34)

#define FAULT_IRQ_CCR_NONBASETHRDENA UINT32_C(1)
#define FAULT_IRQ_FPCCR_LSPACT       UINT32_C(1)

/* The T bit: Thumb state, no exception number */
#define FAULT_IRQ_XPSR_THREAD UINT32_C(0x01000000)

#define FAULT_IRQ_STACK_WORDS 128

/* What the core stacks at an exception, without floating point */
typedef struct fault_irq_frame_s {
    uint32_t r[4];
    uint32_t r12;
    uint32_t lr;
    uint32_t pc;
    uint32_t xpsr;
} fault_irq_frame_t;

/* The main stack may be broken, and holds the trace of a fault in an interrupt. The core needs 8 bytes of alignment. */
static struct {
    uint32_t words[FAULT_IRQ_STACK_WORDS];
    fault_irq_frame_t frame;
} fault_irq_stack __attribute__((aligned(8)));

/*
 * The first fault, for a debugger: number of the exception (2 NMI, 3 HardFault, 4 MemManage, from 16 on the
 * interrupts, 16 for number 0), its EXC_RETURN and the main stack pointer. The registers of the faulting code are at
 * PSP if bit 2 of exc_return is set, else at msp.
 */
static volatile struct {
    uint32_t exception;
    uint32_t exc_return;
    uint32_t msp;
} fault_irq_first __attribute__((used));

__attribute__((noreturn)) static void fault_irq_halt(
    void)
{
    /*
     * The watchdog cannot be stopped on every chip. The first feed comes before the handlers, which then have its full
     * time. Each of them runs once.
     */
    for (;;) {
        platform_watchdog_feed();
        fault_run_handlers();
    }
}

/* Runs inside the exception, where a fault is a lockup: registers of the core and static memory only */
__attribute__((used)) static void fault_irq_prepare(
    uint32_t msp,
    uint32_t exc_return)
{
    volatile fault_irq_frame_t *frame = &fault_irq_stack.frame;
    uint32_t exception;

    /* Stays set in Thread mode. Exceptions of a configurable priority then escalate to HardFault. */
    asm volatile("cpsid i");

    /* The fault may be in a task without privilege, which Thread mode would keep. The handlers write to peripherals. */
    asm volatile("mrs %0, control\n"
                 "bic %0, %0, #1\n"
                 "msr control, %0"
                 : "=r"(exception));

    if (fault_irq_first.exception == 0) {
        asm volatile("mrs %0, ipsr" : "=r"(exception));
        fault_irq_first.exception = exception;
        fault_irq_first.exc_return = exc_return;
        fault_irq_first.msp = msp;
    }

    /* The fault may be in an interrupt, which stays active below Thread mode. ARMv8-M always allows it. */
    FAULT_IRQ_CCR |= FAULT_IRQ_CCR_NONBASETHRDENA;
    /* Drops a pending save of the FPU registers, whose address may be what faults */
    FAULT_IRQ_FPCCR &= ~FAULT_IRQ_FPCCR_LSPACT;

    frame->lr = UINT32_MAX;
    frame->pc = (uint32_t) fault_irq_halt & ~UINT32_C(1);
    frame->xpsr = FAULT_IRQ_XPSR_THREAD;
    asm volatile("dsb\n"
                 "isb");
}

/* ARMv8-M: a stack pointer below the limit faults, so the limit moves first */
#if __ARM_ARCH >= 8
#define FAULT_IRQ_SET_LIMIT              \
    "ldr r2, =%c[limit]              \n" \
    "msr msplim, r2                  \n"
#else
#define FAULT_IRQ_SET_LIMIT ""
#endif

/* EXC_RETURN 0xfffffff9: to Thread mode on the main stack, without floating point registers in the frame */
#define FAULT_IRQ_ENTER()                                                                             \
    asm volatile(                                                                                     \
        "mov r0, sp                      \n"                                                          \
        "mov r1, lr                      \n" FAULT_IRQ_SET_LIMIT "ldr r2, =%c[frame]              \n" \
        "mov sp, r2                      \n"                                                          \
        "bl %c[prepare]                  \n"                                                          \
        "mvn r0, #6                      \n"                                                          \
        "bx r0                           \n"                                                          \
        ".ltorg                          \n"                                                          \
        :                                                                                             \
        : [limit] "i"(&fault_irq_stack), [frame] "i"(&fault_irq_stack.frame), [prepare] "i"(fault_irq_prepare))

__attribute__((naked)) void HardFault_Handler(
    void)
{
    FAULT_IRQ_ENTER();
}

/*
 * An access that the MPU forbids. Enabled by ARM_MPU_Enable(); otherwise the fault escalates to a HardFault.
 */
__attribute__((naked)) void MemManage_Handler(
    void)
{
    FAULT_IRQ_ENTER();
}
