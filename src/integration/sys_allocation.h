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
 * Stack size and priority of every task.
 *
 * Stack sizes are in words. FreeRTOS priorities run from 0 (idle) to 16
 * (configMAX_PRIORITIES - 1). The task-creation macros of integration/rtos.h
 * read the entries below by task identifier.
 */

#pragma once

/*
 * System tasks, created by RTOS_TASK_SYSTEM(<id>, ...).
 *
 * Each entry expands to: task name, stack words, priority.
 */
#define SYS_ALLOCATION_TASK_MAIN "main", 880, 1
#define SYS_ALLOCATION_TASK_LOG  "sys log", 128, 2
/* The writer of the fault monitoring opens files, as the recorder does */
#define SYS_ALLOCATION_TASK_FAULT_MONITOR "sys fault", 592, 2
/* Above the log, below the tasks of the control loop */
#define SYS_ALLOCATION_TASK_USB "sys usb", 256, 4
/* Below the receivers, schedules and sensors, so an endless loop there stops it. The tasks below may use the time */
#define SYS_ALLOCATION_TASK_WATCHDOG "sys watchdog", 128, 5
/* The driver of a simulation (native only), below every other task but main: it runs once they all wait */
#define SYS_ALLOCATION_TASK_SIM "sys sim", 256, 1

/*
 * Module-instance tasks, created by RTOS_TASK_MODULE(<id>, ...), named
 * "md <type> <instance>".
 *
 * Each entry expands to: module type in the task name, stack words, priority.
 */
/* FILE calls FatFs, which takes about 1.2 KB of stack for a long name with exFAT */
#define SYS_ALLOCATION_MD_NFCP "nfcp", 704, 2
/* The priority of NFCP, below every schedule; its stack holds a frame of 261 bytes */
#define SYS_ALLOCATION_MD_MONITOR "monitor", 256, 2
/*
 * Above NFCP: tasks of one priority do not share time, so the reads of FILE CHECKSUM, one after the other, would keep
 * the volume from the recorder. Below every schedule
 */
#define SYS_ALLOCATION_MD_RECORDER "recorder", 592, 3
#define SYS_ALLOCATION_MD_SDCARD   "sdcard", 256, 2
#define SYS_ALLOCATION_MD_FPORT    "fport", 256, 7
#define SYS_ALLOCATION_MD_CRSF     "crsf", 256, 7
#define SYS_ALLOCATION_MD_MPU6X00  "mpu6x00", 256, SYS_ALLOCATION_SENSOR_PRIORITY

/*
 * Schedule tasks, created by RTOS_TASK_SCHEDULE(), named "sc <name>".
 *
 * A schedule runs at SYS_ALLOCATION_SC_PRIORITY_BASE + offset, offset 0 to
 * SYS_ALLOCATION_SC_PRIORITY_COUNT - 1.
 */
#define SYS_ALLOCATION_SC_STACK_WORDS    256
#define SYS_ALLOCATION_SC_PRIORITY_BASE  8
#define SYS_ALLOCATION_SC_PRIORITY_COUNT 8

/* Of the task of every sensor driver, above all schedules: none of them delays the read of a sample */
#define SYS_ALLOCATION_SENSOR_PRIORITY (SYS_ALLOCATION_SC_PRIORITY_BASE + SYS_ALLOCATION_SC_PRIORITY_COUNT)
