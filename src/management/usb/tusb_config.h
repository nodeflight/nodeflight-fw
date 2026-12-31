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

/**
 * Configuration of TinyUSB, read by its tusb_option.h
 *
 * CFG_TUSB_MCU is set by the build, per chip.
 */

/* tusb_mcu.h places its interrupt path with __not_in_flash() of the Pico SDK, and usbd.c does not include it */
#if CFG_TUSB_MCU == OPT_MCU_RP2040
#include "pico.h"
#endif

/* The unit tests set OPT_OS_NONE: TinyUSB does not compile with the 64 bit ticks of FreeRTOS on the host */
#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS OPT_OS_FREERTOS
#endif
#define CFG_TUSB_DEBUG 0

#define CFG_TUD_ENABLED        1
#define CFG_TUD_MAX_SPEED      OPT_MODE_FULL_SPEED
#define CFG_TUD_ENDPOINT0_SIZE 64

/* Functions of each class */
#define CFG_TUD_CDC 2
#define CFG_TUD_MSC 1

/*
 * One packet. usb_vcp.c holds the buffer of the transmitter: data in this FIFO cannot be replaced by newer data.
 */
#define CFG_TUD_CDC_TX_BUFSIZE 64
#define CFG_TUD_CDC_RX_BUFSIZE 256

/* One block of usb_msc.c, so a read or write callback handles whole blocks */
#define CFG_TUD_MSC_EP_BUFSIZE 512
