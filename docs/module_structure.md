# NodeFlight module structure

The firmware does not know its modules and drivers by name. The core reads tables that the build generates from the [description files](system/descriptions.md), and creates what the configuration asks for. A new module or driver therefore changes no line of the core.

## Parts

```mermaid
flowchart LR
  subgraph flash["Flash"]
    direction TB
    MT["Module type"]
    PT["Peripheral type"]
    PI["Peripheral instance"]
    RS["Resource"]
    PI --> PT
    PI -->|"accepts"| RS
  end
  subgraph heap["Heap"]
    direction TB
    MI["Module instance"]
    IF["Interface"]
    SC["Schedule"]
    MI -->|"calls"| IF
    SC -->|"runs"| MI
  end
  MT -->|"mod line"| MI
  PI -->|"per line, on first use"| IF
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  classDef sch fill:#eaf6ec,stroke:#7fb08a
  class MT,MI mod
  class PT,PI,RS,IF hw
  class SC sch
  style flash fill:#ffffff,stroke:#aaaaaa
  style heap fill:#ffffff,stroke:#aaaaaa
```

*The flash has what the firmware declares. A configuration line creates an object on the heap from it.*

| Part                | Prefix | Declared by                                                  | Purpose                                                        |
| ------------------- | ------ | ------------------------------------------------------------ | -------------------------------------------------------------- |
| Resource            | `rs`   | [`<family>.nfchip`](hardware_descriptions.md#resources)      | A pin or DMA stream, claimed by one interface                  |
| Peripheral type     | `pp`   | [`<file>.nfperiph`](peripheral_descriptions.md)              | A driver: interface type and resource slots                    |
| Peripheral instance | `pp`   | [`<family>.nfchip`](hardware_descriptions.md#instances)      | A peripheral of the chip, with the resources of each slot      |
| Interface           | `if`   | Created for a peripheral that a module names                 | Functions that a module calls, the same on every chip          |
| Module type         | `md`   | [`<file>.nfmod`](module_description_format.md)               | Arguments, outputs and the init function                       |
| Module instance     | `md`   | `mod` line                                                   | Storage of one module                                          |
| Schedule            | `sc`   | `sch` line                                                   | A task that runs modules in order                              |
| Link                | `lk`   | Output of a module, named by an input                        | A pointer from the input to the output                         |

Other prefixes: `cf` for the configuration loader, `rtos` for the access to the kernel (`src/integration/rtos.h`).

## Interfaces

An interface separates a module from the chip: a module asks for `type=serial`, and the driver of the chip provides the functions.

```mermaid
sequenceDiagram
  participant L as Loader
  participant I as Interface layer
  participant D as Driver
  participant M as Module
  L->>L: per line: check slots, keep template
  L->>I: mod line names the template
  I->>I: allocate, claim the resources
  I->>D: init of the peripheral type
  D-->>I: functions of the interface
  I-->>M: interface, as argument
  M->>D: configure, transfer, ...
```

*A `per` line claims nothing. The interface is created when a module names it.*

| Type          | Functions                                                                                         |
| ------------- | ------------------------------------------------------------------------------------------------- |
| `if_gpio_t`   | `configure`, `set_value`, `get_value`                                                             |
| `if_serial_t` | `configure`, `tx_write`, `tx_wait_done`, `rx_read`                                                |
| `if_pwm_t`    | `configure`: cyclic, tick of a task, bursts, or bursts with capture; `get_period_ticks`, `get_period_sec`, `set_width`, `send`, `receive`, `hold_low` |
| `if_spi_t`    | `get_min_baud_rate`, `configure`, `transfer`, `release`                                           |

- A peripheral has one interface. A second module on it fails the load with `Peripheral busy`.
- A module holds a handle, such as `if_spi_handle_t`, not the address of the interface. `IF_GPIO()`, `IF_SERIAL()`, `IF_PWM()` and `IF_SPI()` give the handle of an interface argument.
- A module calls a function by the type and the handle: `if_spi_transfer(spi, ...)`.
- `hold_low` is for a [fault handler](#fault-handlers).
- `transfer` returns -1 for a transfer that ended early, and the received bytes are then undefined. A caller that ignores the result does not build.
- The driver of an SPI moves the chip select, which `configure` takes. The last argument of `transfer` keeps it low for the next transfer, and `release` raises it.
- `set_width` sets the width of a cyclic pulse. A running pulse keeps its width.
- **No interrupt runs code of a module.** The module gives `configure` an `rtos_event_t`, a task and bits of its notification, and the interrupt notifies that task. The task exists before the call.
- After a failure, the resources claimed for the interface are released, and its memory is not.

## Modules

### Arguments

The loader checks and resolves the words of a `mod` line before it calls the module:

| Kind         | Field of `md_arg_t`        | Content                                                                 |
| ------------ | -------------------------- | ----------------------------------------------------------------------- |
| `peripheral` | `iface`                    | Handle of an interface of the type of the description                   |
| `scheduler`  | `sched`                    | Schedule                                                                |
| `link`       | `name`                     | Name of the output, for `lk_request()`                                  |
| `link` with `list` | `list`               | Count and a pointer per input. The loader requests the links itself     |
| `const`      | `const_int`, `const_float` | Value                                                                   |
| `string`     | `name`                     | Word                                                                    |

An optional argument given as `-` is zero, or NULL for a pointer. The generated header names the index of each argument, such as `ARITHMETIC_ADD_F_ARG_IN`.

### Init function

```c
typedef int md_init_t(const md_decl_t *md, const char *name, md_arg_t *args, void *storage);
```

| Parameter | Content                                                                       | Valid                       |
| --------- | ----------------------------------------------------------------------------- | --------------------------- |
| `name`    | Name of the instance, NULL for `-`                                            | Always                      |
| `args`    | Arguments in the order of the description                                     | During the init function    |
| `storage` | Memory of the instance, zeroed                                                | Always, never freed         |

The module declares the type of its storage with `MD_STORAGE(<name>, <type>);`, or `MD_NO_STORAGE(<name>);` without one, where the name is that of the init function without `_init`. A module without either line fails the link.

```mermaid
flowchart LR
  A["Configure<br>interfaces"] --> F["Register a<br>fault handler"] --> B["Publish outputs<br><i>lk_register</i>"] --> C["Request inputs<br><i>lk_request</i>"] --> D["Join the schedule<br><i>sc_register_client</i>"]
  classDef t fill:#eaf1fa,stroke:#7a9cc6
  classDef o fill:#ffffff,stroke:#aaaaaa,stroke-dasharray:4
  class A,B,C,D t
  class F o
```

*Usual order of an init function. A fault handler is for hardware that runs on without the firmware.*

- It returns 0, or a negative value on an error, also when one of the calls fails. The loader then reports `Cannot init <type>` with the file and the line. The load status has the first report of the line, so a call of `cf_error()` before, by the module or by a failed call such as `lk_request()`, gives the cause.
- The inputs are set at the `end` of the stage, before the first run.

### Source of a schedule

A module with a `dir=out` argument sets the period with `sc_configure_source()`, and starts each run with `sc_trigger_handle()`. Its storage holds the handle of `sc_get_handle()`, not the schedule. If an interrupt starts the runs, the module gives the driver the event of `sc_get_trigger()` instead.

| Trigger from             | Example                                     |
| ------------------------ | ------------------------------------------- |
| Interrupt of a timer     | `sch_timer`                                 |
| Another schedule         | `sch_decim`                                 |
| Own task of the module   | Motion sensors, receivers                   |
| Simulated time           | `sch_sim`                                   |

`sch_decim` calls `sc_follow()` in its init function instead. The kernel then counts the runs of the source and triggers the target, so the module has no storage and runs no code later. The period is that of the source times n. `sc_get_period()` calculates it, and it is final at the `end` of the stage: the source can get its own source on a later line.

[Scheduling](system/scheduling.md) describes the behaviour.

### Schedule of an earlier stage

The loader refuses it, except for an argument with [`any_stage`](module_description_format.md#kinds-and-structural-types):

| Call | Use | Example |
| ---- | --- | ------- |
| `sc_follow()` | A schedule of the own stage runs after every n-th run of it | `sch_decim` |
| `sc_register_observer()` | The kernel runs a function after the modules of each run. For privileged modules only | `recorder` |

### Tasks

`src/integration/sys_allocation.h` lists the stack size and the priority of every task. A macro creates the task from its entry:

| Macro                | Task                                         | Stack                       | Control block |
| -------------------- | -------------------------------------------- | --------------------------- | ------------- |
| `RTOS_TASK_SYSTEM`   | Loader, log, USB, simulation                 | Static                      | Static        |
| `RTOS_TASK_MODULE`   | Of a module instance, `md <type> <instance>` | In the storage of the module | Allocated by the macro |
| `RTOS_TASK_SCHEDULE` | Of a schedule, `sc <name>`                   | An allocation of its own    | Allocated by the macro |

For a mutex or a queue, the storage holds a handle, such as `rtos_mutex_t`, as for an interface and a schedule. `rtos_mutex_init()` or `rtos_queue_init()` allocates the object in the memory of the kernel, and can fail. Each use checks that the handle is initialized, is of the right kind, and belongs to the stage of the task. A task of a [privileged module](system/memory.md#heap) or of the firmware can use the objects of every stage.

Modules call the functions of `rtos.h`, not FreeRTOS.

### Waiting

**A function that a schedule calls does not stall from an operation without a limit in time.** This holds for the interfaces and for every other function that the run of a client may call.

1. Prefer a way to synchronise that does not wait: a link, a notification, or a ring with one reader and one writer.
2. Otherwise do it as best effort: give up after a time, and report that to the caller.

For example, `log_println()` with a full queue drops the line and counts it.

The rule is about waits in a working system: for other tasks, locks, full buffers and external parts. It asks for no timeout against a failure inside the MCU, such as an SPI transfer that never ends.

A lower priority does not make a wait harmless: with the scheduler suspended or in a critical section, no schedule runs, whichever task asked for it. `uxTaskGetSystemState()`, `uxTaskCallForEachTask()` and `xTaskGetHandle()` of FreeRTOS go through all tasks that way, so a call to one of them fails the build.

### Memory

[Memory](system/memory.md#heap) is taken during the load only: in the init function of the module, or in a function that it calls. After the load, `rtos_alloc()` and `rtos_alloc_stage()` return -1 and log the request.

| Rule                                                        | Enforced by                                                          |
| ----------------------------------------------------------- | -------------------------------------------------------------------- |
| Storage comes from the loader, before it reads the arguments | `MD_STORAGE()`                                                      |
| A module allocates only what has a size from the configuration, with `rtos_alloc()` in its init function, and only a privileged module does | `tools/fault_tests.py`, with the list of modules that may |
| No allocation by another task than the loader               | The same tests, on the computer: drivers of the chips are not covered |
| No dynamic objects of FreeRTOS                              | Do not compile                                                       |
| The result of an allocation is checked                      | Does not compile otherwise                                           |

`rtos_alloc()` reports `Out of memory` itself. The caller returns its own error without a text.

### Log

| Function                                             | Queue full     | For                                                        |
| ---------------------------------------------------- | -------------- | ---------------------------------------------------------- |
| `log_println()`                                      | Drops the line and counts it | Every task, and the init and run of a schedule client |
| `log_synced_println()`, `log_synced_finish_line()`   | Waits          | The task `main` only: init functions, `configure()` of a driver |

The log reports dropped lines as `... dropped <n> messages`.

On the computer, in the unit tests and the simulation, a call that waits ends the program in any other task than `main`, also while the queue has room: `[log error]: Waiting log call in task <task>: <line>`. A device waits.

### Time

| | Model time | RTOS time |
| --- | --- | --- |
| Interface | `src/core/model_time.h` | `src/integration/rtos.h` |
| Type | `model_time_t`, 64-bit microseconds | `rtos_tick_t`, and microseconds in 32 bits |
| For | Time from run to run | Timeouts and delays |

The compiler refuses to mix the [two clocks](system/time.md#two-clocks). A module that measures a control time with RTOS time compiles, and its result in a simulation depends on the speed of the build machine. A delay shorter than a tick is `rtos_busy_wait_us()`: a loop on the model time never ends in a simulation. No module includes `systime.h`.

### Files

A module uses files through `src/core/file.h`, never in a task of a schedule or above, and not FatFs itself. Its init function allocates each file object that it opens later with `file_alloc()`. While a file is open for writing, the functions that would replace, remove or rename it return `FILE_BUSY`, and NFCP `FILE` answers `BUSY`.

### Fault handlers

A module that needs a safe state when the firmware halts registers a function with `fault_register_handler()` (`src/core/fault.h`), see [Fault halt](system/safety.md#fault-halt). The module decides what is safe: to hold a position can be, as well as to switch an output off. There is room for 16 handlers. A further one stops the load with `Fault handlers >16`.

```mermaid
flowchart LR
  A["Assert,<br>stack overflow"] --> X["Exception"]
  B["Processor fault"] --> X
  X --> P["Mask interrupts,<br>new stack"] --> H["Next handler"]
  H -->|"returns"| H
  H -->|"faults"| X
  H -->|"none left"| E["Endless loop"]
  classDef bad fill:#fbe3e3,stroke:#c06060
  classDef t fill:#eaf1fa,stroke:#7a9cc6
  class A,B,X bad
  class P,H,E t
```

*The handlers run outside of the exception. A fault in one handler is a new exception, and the handlers that are left still run.*

A handler uses no kernel, lock, memory allocation or log, takes less than 300 bytes of stack, and ends in a bounded time. None runs twice.

The argument of a handler is an object in the memory of the kernel, such as the interface of `if_pwm_get()`. The storage of the module fails an assert: another module of the stage can have overwritten it before the fault.

| Halt                                                     | Handlers run                                        |
| -------------------------------------------------------- | --------------------------------------------------- |
| HardFault, MemManage, BusFault, UsageFault               | Yes                                                 |
| `RTOS_ASSERT`, assert of FreeRTOS, stack overflow        | Yes, over `bkpt 255`, which is a HardFault          |
| The same with a debugger connected                       | No: the core stops at the `bkpt`                    |
| Overflow of the main stack, in an interrupt              | Yes. On STM32 and nRF52, also when the core cannot store the exception frame |
| Interrupt without a handler, NMI                         | Yes                                                 |
| Out of memory, or another error of the load              | No: the load stops, and the stages before run on    |
| Endless loop, STM32                                      | Yes, after 0.5 to 0.65 s. With the interrupts masked, or in an interrupt of priority 0: no, the chip resets after at most 50 ms |
| Endless loop, nRF52840 and RP2350                        | No: the chip resets after 0.5 s, which releases the pins |
| Native target                                            | No: a failed assert ends the process                |

On the STM32F7, an access to the first 8 KiB of the address space, as through a null pointer, is a MemManage fault, and so is a write anywhere below the RAM. `fault_irq_first` holds the exception, its EXC_RETURN and the main stack pointer of the first fault for a debugger. An interrupt has the number 16 plus its number in the vector table.

### Watchdog

The task `sys watchdog` calls `platform_watchdog_feed()` (`src/core/platform.h`) every 20 ms, and so does the endless loop of the fault halt. No module or driver calls it. The task has priority 5, below the receivers, the schedules and the sensors, and above USB, recorder, log, NFCP and SD card:

- An endless loop in a receiver, a schedule, a sensor task or an interrupt stops the feed.
- An overload that leaves no time at priority 5 for 0.5 s counts as an endless loop.
- An endless loop in USB, the recorder, the log, NFCP or the SD card is not noticed. It is safe, as these tasks run below all schedules, which go on.

`platform_post_init()` starts the watchdog of the chip:

| Chip | Watchdog | Without a feed |
| ---- | -------- | -------------- |
| STM32F4, STM32F7 | Window watchdog, 38 to 50 ms by the bus clock. Its early interrupt, priority 0, reloads it up to 12 times in a row | The 13th interrupt is a failed assert, after 0.50 s (F7), 0.56 s (F411), 0.60 s (F446) or 0.64 s (F405). The chip resets if the interrupt cannot run |
| nRF52840 | Watchdog timer, 0.5 s, no interrupt | Reset of the chip |
| RP2350 | Watchdog, 0.5 s, no interrupt | Reset of the chip |

It pauses while a debugger halts the core. The native target has none.

After a reset by the watchdog, the load stops with `Watchdog reset` before it opens a configuration. Only a power cycle or a reset by the pin ends this state, see [Reset cause](identity.md#reset-cause).

## Load

```mermaid
flowchart TB
  L["Next line"] --> K{"Instruction"}
  K -->|"per"| P["Check the slots, keep the template"]
  K -->|"sch"| S["Create the schedule and its task"]
  K -->|"mod"| M["Allocate the storage, resolve the arguments,<br>call the init function"]
  K -->|"inc"| Q["Queue the file"]
  K -->|"end"| E["Connect the links of the stage"] --> C["Check the periods,<br>init the clients, start the schedules"]
  P & S & M & Q & C --> L
  classDef t fill:#eaf1fa,stroke:#7a9cc6
  classDef s fill:#eaf6ec,stroke:#7fb08a
  class L,P,M,Q t
  class S,E,C s
```

*The task `main` runs the loader. The first error stops it, and the stages started before run on.*

| Step                | Rule                                                                                             |
| ------------------- | ------------------------------------------------------------------------------------------------ |
| Links               | Connected per stage: the order of `mod` lines in a stage does not matter, and a link reaches earlier stages |
| Period              | A schedule without a source fails with `No period <name>`, at its `sch` line                     |
| Check of a constant | `sc_register_checked_client()`, for limits that depend on the period: the source can come after the module |
| Clients             | A module of a stage that fails never runs, also not in a schedule that runs already              |

| Limit of the loader       | Value                      |
| ------------------------- | -------------------------- |
| Characters in a line      | 509                        |
| Words in a line           | 32                         |
| Files waiting for `inc`   | 15                         |

[Configuration and start](system/startup.md) describes the stages, and [Device identity and load status](identity.md) the report of an error.

## Run

```mermaid
flowchart LR
  T["Trigger"] --> R1["Module 1"] --> R2["Module 2"] --> R3["Module n"] --> TP["Taps"] --> W["Wait"]
  W --> T
  R1 -.->|"pointer"| R2
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef sch fill:#eaf6ec,stroke:#7fb08a
  classDef data fill:#fff3c4,stroke:#b8962e
  class R1,R2,R3 mod
  class T,W sch
  class TP data
```

*One run of a schedule: its modules in the order of their `mod` lines, then its taps.*

- **A link is a pointer** in the storage of the reader to the output of the writer. A read is one access, without a copy or a lock. [Data exchange between schedules](system/scheduling.md#data-exchange-between-schedules) tells what a reader sees.
- **A tap** (`sc_tap_t`) observes the runs from outside the configuration, for a monitor or a recorder. It is added and removed at run time, without an allocation. It never blocks, since the schedule waits for it. The task that adds or removes one has a priority below every schedule, or is a client of that schedule.
