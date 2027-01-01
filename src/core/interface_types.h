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

#include "core/interface.h"
#include "core/scheduler.h"
#include "integration/kernel_object.h"
#include "integration/rtos.h"
#include <stdbool.h>

typedef struct if_gpio_s if_gpio_t;

/** The interface as a module holds it, see if_handle_t */
typedef struct if_gpio_handle_s {
    uint16_t index;
} if_gpio_handle_t;

typedef struct if_gpio_cf_s if_gpio_cf_t;

typedef enum if_gpio_mode_s {
    GPIO_MODE_OUT = 0,
    GPIO_MODE_IN,
    GPIO_MODE_IN_EDGE
} if_gpio_mode_t;

typedef enum if_gpio_pull_s {
    GPIO_PULL_NONE = 0,
    GPIO_PULL_UP,
    GPIO_PULL_DOWN
} if_gpio_pull_t;

typedef enum if_gpio_edge_s {
    GPIO_EDGE_RISING = 0,
    GPIO_EDGE_FALLING,
    GPIO_EDGE_BOTH
} if_gpio_edge_t;

/* The mode of a pin; the member of u in use follows from mode, GPIO_MODE_OUT has none */
struct if_gpio_cf_s {
    if_gpio_mode_t mode;
    union {
        /* GPIO_MODE_IN */
        struct {
            if_gpio_pull_t pull;
        } in;
        /* GPIO_MODE_IN_EDGE: an input that notifies a task at each edge */
        struct {
            if_gpio_pull_t pull;
            if_gpio_edge_t edge;
            /* The task exists already */
            rtos_event_t event;
        } in_edge;
    } u;
};

struct if_gpio_s {
    if_header_t header;

    /**
     * Sets the mode of the pin; a later call replaces it
     *
     * @return 0, or -1 after reporting the reason with cf_error()
     */
    int (*configure)(
        if_gpio_t *iface,
        const if_gpio_cf_t *config);

    /**
     * Sets the level of an output, true for high
     *
     * A call before configure() sets the level that GPIO_MODE_OUT starts with, so the pin has no pulse of the other
     * level.
     */
    void (*set_value)(
        if_gpio_t *iface,
        bool value);

    bool (*get_value)(if_gpio_t *iface);
};

/** Converts the if_handle_t of an argument */
#define IF_GPIO(_HANDLE) ((if_gpio_handle_t) {.index = (_HANDLE).index})

/** Returns the interface of a handle, for the firmware: a module calls the functions below */
static inline if_gpio_t *if_gpio_get(
    if_gpio_handle_t handle)
{
    return kernel_object_get(handle.index, KERNEL_OBJECT_GPIO);
}

int if_gpio_configure(
    if_gpio_handle_t handle,
    const if_gpio_cf_t *config);

void if_gpio_set_value(
    if_gpio_handle_t handle,
    bool value);

/** if_gpio_set_value() in the kernel, see integration/gate.h */
void if_gpio_set_value_kernel(
    if_gpio_handle_t handle,
    bool value);

bool if_gpio_get_value(if_gpio_handle_t handle);

/** if_gpio_get_value() in the kernel, see integration/gate.h */
bool if_gpio_get_value_kernel(if_gpio_handle_t handle);

typedef struct if_serial_s if_serial_t;

/** The interface as a module holds it, see if_handle_t */
typedef struct if_serial_handle_s {
    uint16_t index;
} if_serial_handle_t;

typedef struct if_serial_cf_s if_serial_cf_t;

/**
 * The TX line is inverted, which means active low. A port over USB has no levels, and ignores the flag.
 */
#define IF_SERIAL_INVERTED_TX 0x00000001

/**
 * The RX line is inverted, which means active low. A port over USB has no levels, and ignores the flag.
 */
#define IF_SERIAL_INVERTED_RX 0x00000002

/**
 * The protocol has a frame delimiter character
 *
 * In case of having a frame delinmiter, two things may happen:
 *
 * 1. the serial backend may use the delimiter to hint when to wake up the task for further processing, to reduce the
 *    number of task switches. It is not required however.
 * 2. The backend must stop rx_read operation on the frame delimiter, so if a frame delimiter is received, the rx_read
 *    operation is interrupted and data is returned, including the frame delimiter. This makes it possible to assume
 *    a frame start always occurs at first byte in a buffer if previous buffer ended with the frame delimiter.
 *
 * Useful for protocols similar to HDLC, to reduce the amount of task switching, or for line buffered input with frame
 * delimiter set to '\n'
 *
 * If set, also set the frame_delimiter parameter in the configuration struct.
 */
#define IF_SERIAL_HAS_FRAME_DELIMITER 0x00000004

/**
 * The protocol has frames without a delimiter character, sent without pauses
 *
 * The serial backend may wait for a pause on the line, or for a nearly full buffer, before it wakes up the reader,
 * instead of doing so per byte. rx_read may still return any part of a frame.
 */
#define IF_SERIAL_WAKE_ON_IDLE 0x00000008

struct if_serial_cf_s {
    uint32_t baudrate;
    /* At least 2 to send: a port that sends from a ring keeps one byte free, and refuses size 1 */
    uint16_t tx_buf_size;
    uint16_t rx_buf_size;
    uint32_t flags;

    uint8_t frame_delimiter;

    void *storage;
};

struct if_serial_s {
    if_header_t header;

    /*
     * Returns 0, or -1 for a port that does not work with this configuration, such as a baud rate out of range. It logs
     * the reason, but does not call cf_error(), which records the end of the load: stdout and nfcp load on without the
     * port. A module that cannot work without it calls cf_error() itself
     */
    int (*configure)(
        if_serial_t *iface,
        const if_serial_cf_t *config);

    int (*tx_write)(
        if_serial_t *iface,
        const void *buf,
        int bytes);

    void (*tx_wait_done)(
        if_serial_t *iface,
        rtos_tick_t timeout);

    int (*rx_read)(
        if_serial_t *iface,
        uint8_t *dst,
        int dst_size,
        rtos_tick_t timeout);
};

/** Converts the if_handle_t of an argument */
#define IF_SERIAL(_HANDLE) ((if_serial_handle_t) {.index = (_HANDLE).index})

/** Returns the interface of a handle, for the firmware: a module calls the functions below */
static inline if_serial_t *if_serial_get(
    if_serial_handle_t handle)
{
    return kernel_object_get(handle.index, KERNEL_OBJECT_SERIAL);
}

int if_serial_configure(
    if_serial_handle_t handle,
    const if_serial_cf_t *config);

int if_serial_tx_write(
    if_serial_handle_t handle,
    const void *buf,
    int bytes);

void if_serial_tx_wait_done(
    if_serial_handle_t handle,
    rtos_tick_t timeout);

/** The most bytes that one read gives a task of a stage. More wait for the next read */
#define IF_SERIAL_STAGE_READ_MAX 64

int if_serial_rx_read(
    if_serial_handle_t handle,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout);

/** if_serial_rx_read() in the kernel, see integration/gate.h */
int if_serial_rx_read_kernel(
    if_serial_handle_t handle,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout);

typedef struct if_pwm_s if_pwm_t;

/** The interface as a module holds it, see if_handle_t */
typedef struct if_pwm_handle_s {
    uint16_t index;
} if_pwm_handle_t;

typedef struct if_pwm_cf_s if_pwm_cf_t;

typedef enum if_pwm_mode_e {
    PWM_MODE_CYCLIC = 0,
    PWM_MODE_TICK,
    PWM_MODE_BURST,
    PWM_MODE_BURST_CAPTURE
} if_pwm_mode_t;

typedef struct if_pwm_burst_cf_s {
    /**
     * Pulses per second, at the resolution that the driver chooses, see get_period_ticks()
     */
    uint32_t frequency_hz;

    /**
     * Pulses of each burst
     */
    uint16_t pulses_count;
} if_pwm_burst_cf_t;

/* The mode of an output; the member of u in use follows from mode */
struct if_pwm_cf_s {
    if_pwm_mode_t mode;
    union {
        /* PWM_MODE_CYCLIC: repeats one pulse without end, such as that of a servo. The line is low until set_width() */
        struct {
            /**
             * Pulses per second. The driver takes the closest rate that it has, and logs it
             */
            uint32_t frequency_hz;

            /**
             * Least ticks from the start of a pulse to the next, for the resolution of the widths: 20000 for steps of
             * 1 us at 50 Hz. get_period_ticks() returns the ticks that the driver chose
             */
            uint32_t period_ticks_min;
        } cyclic;

        /* PWM_MODE_TICK: notifies a task once per period, without a pulse. A connected pin stays low */
        struct {
            /**
             * Periods per second, as in cyclic
             */
            uint32_t frequency_hz;

            /**
             * Least ticks of a period, for its accuracy
             */
            uint32_t period_ticks_min;

            /**
             * The notifications start before configure() returns
             */
            sc_trigger_t trigger;
        } tick;

        /* PWM_MODE_BURST: sends pulses once per send(), such as a DShot frame; the line is low in between. Needs DMA */
        if_pwm_burst_cf_t burst;

        /* PWM_MODE_BURST_CAPTURE: as PWM_MODE_BURST with an inverted line, high in between with low pulses. After each
         * burst the line is an input with a pull-up until the next one, and the driver captures its edges, such as the
         * answer of an ESC with bidirectional DShot. The channels of one timer have the same schedule. */
        struct {
            if_pwm_burst_cf_t burst;

            /**
             * Most widths that receive() returns
             */
            uint16_t widths_count;
        } burst_capture;
    } u;
};

struct if_pwm_s {
    if_header_t header;

    /**
     * Configures the output
     *
     * @return 0, or -1 if the hardware cannot serve the configuration
     */
    int (*configure)(
        if_pwm_t *iface,
        const if_pwm_cf_t *config);

    /**
     * Returns the ticks from the start of a pulse to the next, the unit of the pulse widths; valid after configure()
     */
    uint32_t (*get_period_ticks)(const if_pwm_t *iface);

    /**
     * Returns the time from the start of a pulse to the next in seconds, at the rate that the driver chose; valid after
     * configure()
     */
    float (*get_period_sec)(const if_pwm_t *iface);

    /**
     * Sets the width of the pulses, in PWM_MODE_CYCLIC; 0 gives none, and a period or more a constant high
     *
     * A running pulse keeps its width. The new one starts within two periods. Of several calls in a period, the last
     * one counts. Only one task calls it.
     *
     * @param width in ticks of get_period_ticks()
     */
    void (*set_width)(
        if_pwm_t *iface,
        uint32_t width);

    /**
     * Starts a burst, in PWM_MODE_BURST and PWM_MODE_BURST_CAPTURE, and returns without waiting for its end
     *
     * A burst that follows without a pause joins the previous one: pulses of width 0 at its end keep the line idle. In
     * PWM_MODE_BURST_CAPTURE, it ends the capture and drops what receive() has not taken.
     *
     * The driver reads the widths by task_memory_read() only, for every caller: the memory can be that of a stage, whose
     * rights only that function knows (integration/task_memory.h). Before, it checks count against the room that it
     * copies to. Not with interrupts masked: a fault in the copy is that of the calling task.
     *
     * @param widths the widths of the pulses in ticks, in the memory of the calling task, copied
     * @param count as many as configured
     * @return 0, or -1 while a burst is running or for another count
     */
    int (*send)(
        if_pwm_t *iface,
        const uint32_t *widths,
        uint16_t count);

    /**
     * Takes what the line received since the last burst, in PWM_MODE_BURST_CAPTURE, without waiting
     *
     * The widths are the times between the edges, low and high in turn, and start with a low one. The level after the
     * last edge has no width. A width of up to 3 periods of a pulse is exact; a longer one may be wrong.
     *
     * The driver writes the widths by task_memory_write() only, as send() reads them.
     *
     * @param widths receives the widths, in the ticks of get_period_ticks(), in the memory of the calling task
     * @param count room of widths; later ones are dropped, as those after widths_count
     * @return the number of widths, 0 if there is none or they were taken, or -1 while the burst is running
     */
    int (*receive)(
        if_pwm_t *iface,
        uint32_t *widths,
        uint16_t count);

    /**
     * Takes the pin from the timer and holds it low until a reset, in any mode; valid after configure()
     *
     * For a fault handler (core/fault.h), so it is called with interrupts masked. It does not wait: a running pulse
     * ends early. The other channels of the timer go on with their last widths.
     */
    void (*hold_low)(if_pwm_t *iface);
};

/** Converts the if_handle_t of an argument */
#define IF_PWM(_HANDLE) ((if_pwm_handle_t) {.index = (_HANDLE).index})

/** Returns the interface of a handle, for the firmware: a module calls the functions below */
static inline if_pwm_t *if_pwm_get(
    if_pwm_handle_t handle)
{
    return kernel_object_get(handle.index, KERNEL_OBJECT_PWM);
}

int if_pwm_configure(
    if_pwm_handle_t handle,
    const if_pwm_cf_t *config);

uint32_t if_pwm_get_period_ticks(if_pwm_handle_t handle);

float if_pwm_get_period_sec(if_pwm_handle_t handle);

void if_pwm_set_width(
    if_pwm_handle_t handle,
    uint32_t width);

/** if_pwm_set_width() in the kernel, see integration/gate.h */
void if_pwm_set_width_kernel(
    if_pwm_handle_t handle,
    uint32_t width);

int if_pwm_send(
    if_pwm_handle_t handle,
    const uint32_t *widths,
    uint16_t count);

/** if_pwm_send() in the kernel, see integration/gate.h */
int if_pwm_send_kernel(
    if_pwm_handle_t handle,
    const uint32_t *widths,
    uint16_t count);

int if_pwm_receive(
    if_pwm_handle_t handle,
    uint32_t *widths,
    uint16_t count);

/** if_pwm_receive() in the kernel, see integration/gate.h */
int if_pwm_receive_kernel(
    if_pwm_handle_t handle,
    uint32_t *widths,
    uint16_t count);

typedef struct if_spi_s if_spi_t;

/** The interface as a module holds it, see if_handle_t */
typedef struct if_spi_handle_s {
    uint16_t index;
} if_spi_handle_t;

typedef struct if_spi_cf_s if_spi_cf_t;

typedef enum if_spi_mode_s {
    SPI_MODE_LEADING_HIGH = 0,
    SPI_MODE_LEADING_LOW,
    SPI_MODE_TRAILING_HIGH,
    SPI_MODE_TRAILING_LOW
} if_spi_mode_t;

/* The chip select during and after a transfer */
typedef enum if_spi_cs_e {
    /* Low during the transfer, high after it */
    SPI_CS_RELEASE = 0,
    /* Low during the transfer and after it, until a transfer with another value or release() */
    SPI_CS_KEEP,
    /* High: clocks for a device that is not selected */
    SPI_CS_OFF
} if_spi_cs_t;

struct if_spi_cf_s {
    /**
     * Maximum allowed baud rate
     *
     * The baudrate will be determined by the current clock setup and hardware abilities, but will never exceed
     * specified baud rate: configure() fails below get_min_baud_rate()
     *
     * Unit in Hertz
     */
    uint32_t max_baud_rate;

    /**
     * SPI mode
     *
     * Sampling can either be done on leading or trailing edge of clock. Clock can either be active high or low.
     */
    if_spi_mode_t mode;

    /**
     * Chip select of the device, active low, not none
     *
     * The driver configures the pin and moves it.
     */
    if_gpio_handle_t cs;

    /**
     * Shortest time from the last clock to the rise of the chip select, in microseconds
     */
    uint8_t cs_hold_us;
};

struct if_spi_s {
    if_header_t header;

    /**
     * Returns the slowest baud rate of the bus, in Hertz; valid before configure(), and the same after it
     */
    uint32_t (*get_min_baud_rate)(const if_spi_t *iface);

    /**
     * Configures the bus and raises the chip select; a later call replaces the configuration
     *
     * @return 0, or -1 after reporting the reason with cf_error()
     */
    int (*configure)(
        if_spi_t *iface,
        const if_spi_cf_t *config);

    /**
     * Sends and receives length bytes, and waits for the end
     *
     * After an error the content of rx_buf is undefined, and the device may have received a part of tx_buf. The bus is
     * idle, and the chip select has the level that cs gives, as after a success.
     *
     * @param tx_buf NULL sends 0xff
     * @param rx_buf NULL drops the received bytes
     * @return 0, or -1 if the transfer ended early
     */
    __attribute__((warn_unused_result)) int (*transfer)(
        if_spi_t *iface,
        const uint8_t *tx_buf,
        uint8_t *rx_buf,
        int length,
        if_spi_cs_t cs);

    /**
     * Raises the chip select after a transfer with SPI_CS_KEEP
     */
    void (*release)(if_spi_t *iface);
};

/** Converts the if_handle_t of an argument */
#define IF_SPI(_HANDLE) ((if_spi_handle_t) {.index = (_HANDLE).index})

/** Returns the interface of a handle, for the firmware: a module calls the functions below */
static inline if_spi_t *if_spi_get(
    if_spi_handle_t handle)
{
    return kernel_object_get(handle.index, KERNEL_OBJECT_SPI);
}

uint32_t if_spi_get_min_baud_rate(if_spi_handle_t handle);

int if_spi_configure(
    if_spi_handle_t handle,
    const if_spi_cf_t *config);

/** if_spi_configure() in the kernel, see integration/gate.h */
int if_spi_configure_kernel(
    if_spi_handle_t handle,
    const if_spi_cf_t *config);

/**
 * The longest transfer of a task of a stage, in bytes; the call halts for a longer one. The longest in use is a sample of
 * mpu6x00, 15 bytes. A task of the firmware has no limit
 */
#define IF_SPI_STAGE_TRANSFER_MAX 32

/** The arguments of a transfer, see if_spi_s: a gate takes four words at most */
typedef struct if_spi_transfer_args_s {
    const uint8_t *tx_buf;
    uint8_t *rx_buf;
    int32_t length;
    if_spi_cs_t cs;
} if_spi_transfer_args_t;

__attribute__((warn_unused_result)) int if_spi_transfer_args(
    if_spi_handle_t handle,
    const if_spi_transfer_args_t *args);

/** if_spi_transfer_args() in the kernel, see integration/gate.h */
__attribute__((warn_unused_result)) int if_spi_transfer_args_kernel(
    if_spi_handle_t handle,
    const if_spi_transfer_args_t *args);

__attribute__((warn_unused_result)) static inline int if_spi_transfer(
    if_spi_handle_t handle,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    return if_spi_transfer_args(
        handle, &(const if_spi_transfer_args_t) {.tx_buf = tx_buf, .rx_buf = rx_buf, .length = length, .cs = cs});
}

void if_spi_release(if_spi_handle_t handle);
