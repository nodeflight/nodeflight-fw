# NodeFlight module structure

Declaration macros collect modules, peripherals and resources into linker
sections. The core iterates over those sections while it reads the
configuration. Names: pp = peripheral, rs = resource, if = interface,
md = module, sc = schedule, lk = link, cf = configuration, rtos = RTOS
access (`src/integration/rtos.h`).

## 1. Parts

| Part                | Declared by                 | Lives in           |
| ------------------- | --------------------------- | ------------------ |
| Resource            | `RS_DECL`                   | section, flash     |
| Peripheral type     | `PP_TYPE_DECL`              | plain const        |
| Peripheral instance | `PP_INST_DECL`              | section, flash     |
| Interface           | created by `if_create()`    | heap               |
| Module type         | `MD_DECL`                   | section, flash     |
| Module instance     | created by the module init  | heap               |
| Schedule            | `sch` config line           | heap, FreeRTOS task|
| Link source         | `lk_register()`             | heap               |

Heap objects come from `rtos_malloc()`: zeroed memory, never NULL (an
exhausted heap halts the device through an assert), never freed.

```mermaid
flowchart LR
  subgraph flash["flash: declarations"]
    RS["RS_DECL pin_d08"]
    PI["PP_INST_DECL uart3"]
    PT["PP_TYPE_DECL uart"]
    RL["rscs[]: allowed resources"]
    MD["MD_DECL stdout"]
  end
  subgraph heap["heap: created while loading"]
    IF["interface"]
    MI["module instance"]
    SCH["schedule (sch line)<br>task, clients"]
    OM["other module instance"]
  end
  PI -->|decl| PT
  PI --> RL
  RL -->|"per line + if_create()"| IF
  IF -->|claims| RS
  MD -->|"mod line: md->init()"| MI
  IF -->|module arg| MI
  MI -->|"sc_register_client()"| SCH
  MI -->|"link: pointer into its storage"| OM
```

Configuration lines connect the parts. `per` stores a template, `mod`
instantiates a module, `sch` creates a schedule. Arguments are positional:
a line takes exactly the words that its instruction, peripheral type or
module type declares. See [configuration.md](configuration.md) for the file
layout.

## 2. Collection by linker sections

`VARSECTION_ATTR` places a declaration in a named section. `VARSECTION_ACCESS`
declares the start and end symbols of that section so C code reads it as an
array. `src/lib/varsection.h` has two variants:

- macOS (`__MACH__`): sections `__DATA,__<section>`, start and end from
  `section$start$` and `section$end$` assembler names.
- ELF/gcc: input section `.<section>.<symbol>`. The linker script defines
  `__<section>_start` and `__<section>_end`.

```c
/* src/lib/varsection.h, ELF variant */
#define VARSECTION_ATTR(_SECTION, _SYMNAME) \
    __attribute__ ((section("." #_SECTION "." #_SYMNAME), used))
#define VARSECTION_ACCESS(_VARTYPE, _SECTION) \
    extern const _VARTYPE __ ## _SECTION ## _start[]; \
    extern const _VARTYPE __ ## _SECTION ## _end[];
```

Three sections exist in the firmware: `nf_peripheral`, `nf_resource`,
`nf_module`. The linker scripts `src/platform/stm32/linker/STM32.ld` and
`src/platform/native/native.ld` use the same pattern for each:

```
PROVIDE_HIDDEN (__nf_module_start = .);
KEEP (*(SORT(.nf_module.*)))
KEEP (*(.nf_module*))
PROVIDE_HIDDEN (__nf_module_end = .);
```

```mermaid
flowchart LR
  A["arithmetic.c<br>MD_DECL(add_f ..)"] --> SA[".nf_module.add_f"]
  B["servo.c<br>MD_DECL(servo ..)"] --> SB[".nf_module.servo"]
  C["stdout.c<br>MD_DECL(stdout ..)"] --> SC[".nf_module.stdout"]
  SA --> SORT["linker: SORT by name"]
  SB --> SORT
  SC --> SORT
  SORT --> ARR["__nf_module_start<br>[ add_f | servo | stdout | ... ]<br>__nf_module_end"]
  ARR --> RD["src/core/module.c<br>VARSECTION_ACCESS(md_decl_t, nf_module)<br>for (md = __nf_module_start; md < __nf_module_end; md++)"]
```

The symbol part of the input section name is the module name for `MD_DECL`,
the peripheral type name for `PP_INST_DECL`, and the declaration name for
`RS_DECL`. It only sets the sort order. Order inside an array has no meaning
to the code. `rs_get_state()` indexes a state array by position in
`nf_resource`.

Core access functions:

| Section         | Element type    | Accessors                                 |
| --------------- | --------------- | ----------------------------------------- |
| `nf_module`     | `md_decl_t`     | `md_init`, `md_get_decl_by_id/_count`     |
| `nf_peripheral` | `pp_inst_decl_t`| `pp_get_by_tag`, `pp_get_by_index/_count` |
| `nf_resource`   | `rs_decl_t`     | `rs_get_by_tag`, `rs_get_by_id/_count`    |

All lookups are linear scans that compare names with `strops_cmp`.

## 3. Resources and peripherals

### Resource: `RS_DECL(_name, _type, _count, _ref)`

A resource is a hardware item that interfaces claim: a pin or a DMA stream.
`_count` is the number of claims allowed, `RS_COUNT_INF` for no limit. `_ref`
is a platform-specific value, such as a pin id. `_type` is a platform value
(`RS_TYPE_GPIO`, `RS_TYPE_DMA`); the core does not read it.

```c
/* src/platform/stm32/hwmap/resource_stm32.c */
RS_DECL(pin_none, RS_TYPE_GPIO, RS_COUNT_INF, GPIO_ID_NONE);
RS_DECL(pin_a00, RS_TYPE_GPIO, 1, GPIO_ID(a00));
RS_DECL(dma_1_4, RS_TYPE_DMA, 1, DMA_ID(1, 4));
```

`rs_allocate()` increments `count_allocated` in the state array and fails
when `count_avail` is reached. Nothing releases a claim.

### Peripheral type: `PP_TYPE_DECL(_name, _type, _num_rscs, _init, _storage_size)`

Defines `pp_<name>_decl`. It is not placed in a section. `_type` is
`pp_type_t` (`PP_GPIO`, `PP_SERIAL`, `PP_PWM`, `PP_SPI`) and names the access
method, not the hardware. `_num_rscs` is the number of resource slots; a
`per` line gives one resource per slot, in slot order. Slots are numbered
from 0, the slot number of `PP_INST_RS()`; a driver names them in an
enumeration that ends with the count. `_init` is called on the new
interface. `_storage_size` is the size of the interface struct, which starts
with the `if_*_t` header.

```c
/* src/platform/stm32/peripheral/uart.c */
PP_TYPE_DECL(
    uart,
    PP_SERIAL,
    UART_NUM_ARGS,
    uart_init,
    sizeof(uart_if_t));
```

A type without resources gives 0 as `_num_rscs`.

`PP_TYPE_EXTERN(_name)` declares the type for use in another file.

### Peripheral instance: `PP_INST_DECL(_name, _tag, _storage, ...)`

Defines a const `pp_inst_<tag>_decl` in section `nf_peripheral`. `_name`
selects the type. `_tag` is the hardware name that `per` lines use. `_storage`
is a pointer to platform data, for example `UART_DEF(UART4, 3)`; the type's
init reads it through `peripheral->storage`. The remaining arguments are
`PP_INST_RS(_slot, _tag, _attr)` entries. `PP_INST_RS_TERMINATION` is
appended by the macro. Each entry fills `pp_inst_rs_t` (`tag`, `slot`,
`attr`).

`_slot` is the resource slot (for a UART: `UART_ARG_PIN_TX`,
`UART_ARG_PIN_RX`, `UART_ARG_DMA_TX`, `UART_ARG_DMA_RX`). `_tag` is an
`RS_DECL` name. `_attr` is platform data; STM32 code uses it as the alternate
function number (`rs->inst->attr & 0x0f` in
`src/platform/stm32/resource/gpio.c`) and as the DMA channel.

```c
/* src/platform/stm32f7xx/stm32f746/hwmap_stm32f746.c, trimmed */
PP_INST_DECL(uart, uart4, UART_DEF(UART4, 3),
    PP_INST_RS(UART_ARG_PIN_TX, pin_none, 0),
    PP_INST_RS(UART_ARG_PIN_TX, pin_a00, 8),
    PP_INST_RS(UART_ARG_PIN_TX, pin_c10, 8),
    PP_INST_RS(UART_ARG_PIN_RX, pin_a01, 8),
    PP_INST_RS(UART_ARG_DMA_TX, dma_1_4, 4),
    PP_INST_RS(UART_ARG_DMA_RX, dma_1_2, 4)
);
```

Native build example, no resources:

```c
/* src/platform/native/host_stdio.c */
PP_TYPE_DECL(host_stdio, PP_SERIAL, 0, host_stdio_init, sizeof(host_stdio_if_t));

PP_INST_DECL(host_stdio, host_stdio, NULL,
    PP_INST_RS_TERMINATION
);
```

```mermaid
flowchart LR
  subgraph inst["PP_INST_DECL(uart, uart4, ...)"]
    DECL["decl"]
    TAG["tag = uart4"]
    ST["storage"]
    subgraph s0["slot 0: TX"]
      R0a["pin_none"]
      R0b["pin_a00"]
      R0c["pin_c10"]
    end
    subgraph s1["slot 1: RX"]
      R1["pin_a01"]
    end
    subgraph s2["slot 2: DMA TX"]
      R2["dma_1_4"]
    end
    subgraph s3["slot 3: DMA RX"]
      R3["dma_1_2"]
    end
  end
  DECL --> PD["pp_uart_decl<br>SERIAL, uart_init, size,<br>4 slots"]
  ST --> UD["UART_DEF(...)"]
  R0a --> X0["RS_DECL pin_none (inf)"]
  R0b --> X1["RS_DECL pin_a00 (1)"]
  R0c --> X2["RS_DECL pin_c10 (1)"]
  R1 --> X3["RS_DECL pin_a01"]
  R2 --> X4["RS_DECL dma_1_4 (1)"]
  R3 --> X5["RS_DECL dma_1_2"]
```

Claiming: a `per` line gives one resource per slot, in slot order.
`cf_process_per()` rejects an unknown peripheral, a word count other than
the slot count, and a resource that is no `PP_INST_RS` entry of its slot
(`pp_get_rs_by_tag(peripheral, slot, tag)`). `if_rs_allocate()` repeats the
lookup when the interface is created, also checks for an `RS_DECL` of the
name, and calls `rs_allocate()` for each resource. The same pin in two `per` lines is legal until both interfaces are
created.

## 4. Interfaces

An interface is the heap object that a module receives. It is created when a
module argument of type peripheral names a `per` tag.

`per <tag> <hw tag> <resource> ...` validates the line (see Claiming
above), stores the hardware tag and the resources, in slot order, in a map in `src/core/config.c` and creates nothing. A later `per` line with
the same tag replaces the entry.

```mermaid
flowchart TB
  L["per uart_st uart3 pin_d08 pin_none dma_1_4 dma_none"]
  L --> W1["uart_st"]
  L --> W2["uart3"]
  L --> W3["pin_d08 pin_none<br>dma_1_4 dma_none"]
  W1 --> M1["template tag, used by mod lines"]
  W2 --> M2["PP_INST_DECL tag"]
  W3 --> M3["one resource per slot:<br>tx, rx, dma_tx, dma_rx"]
```

`md_load_interface(tag, type)` in `src/core/module.c` fetches the stored
words with `cf_get_pp_config(tag)`, rejects an unknown tag, and calls
`if_create(argc, argv, type)` with the argument's subtype as `type`:

1. `pp_get_by_tag(argv[0])` finds the instance declaration.
2. The peripheral type is checked against `type` when not `PP_NONE`.
3. `rtos_malloc(decl->storage_size)` allocates the interface struct.
4. `if_rs_allocate()` resolves and claims the resources, stores them in
   `iface->rscs`.
5. `decl->init(iface)` fills in the function pointers.

Each use of a tag creates a new interface. Two modules that name the same
tag make two interfaces, and the second fails when the resources are used up.

```c
/* src/core/interface.h */
struct if_header_s {
    const pp_inst_decl_t *peripheral;
    if_rs_t *rscs; /* resources in use */
};
```

Each type in `src/core/interface_types.h` starts with `if_header_t header`.
A pointer to any interface casts to `if_header_t *`. Modules cast to the
specific type with `IF_PWM()`, `IF_SPI()`, `IF_GPIO()`, `IF_SERIAL()`.

| `pp_type_t`  | Struct        | Functions                                      |
| ------------ | ------------- | ---------------------------------------------- |
| `PP_GPIO`    | `if_gpio_t`   | `configure`, `set_value`, `get_value`          |
| `PP_SERIAL`  | `if_serial_t` | `configure`, `tx_write`, `tx_wait_done`, `rx_read` |
| `PP_PWM`     | `if_pwm_t`    | `configure` (timer and PWM, callback per cycle)|
| `PP_SPI`     | `if_spi_t`    | `configure`, `transfer`                        |

`if_create()` returns NULL on failure after reporting the reason with
`cf_error()`: an unknown peripheral, a type mismatch, a resource that does
not fit its slot, a resource in use, or a failing `init`. A resource count
other than the slot count returns NULL without a report; `cf_process_per()`
rejects such a line before.
Resources claimed before the failure are not released (`TODO` in
`if_rs_allocate()`).

## 5. Modules

### Declaration

```c
MD_DECL(_name, _init, MD_DECL_ARGS(...), MD_DECL_OUTPUTS(...));
```

`MD_DECL` defines `md_<name>_decl` in section `nf_module`. `_name` is the
type name in `mod` lines. `MD_DECL_ARGS` and `MD_DECL_OUTPUTS` expand to
designated initializers, so `MD_DECL` takes them as its variable arguments.
Both are optional: a module without `MD_DECL_ARGS` takes no arguments, and
`servo` has no outputs.

`MD_ARG_DECL(_name, _mode, _type, _subtype)`. The list ends with a zero
entry, added by `MD_DECL_ARGS`. A `mod` line gives one word per argument, in
declaration order; a word count other than the argument count rejects the
line. The configuration does not read `_name`; the NFCP capability class
(`src/module/nfcp/nfcp_cls_cap.c`) reports it to the host, which maps names
to positions. `md_init()` passes the arguments to the init function in
declaration order, in an array of `MD_MAX_ARGS` (16).

| Type                     | Word                | `md_arg_t` field | Subtype         |
| ------------------------ | ------------------- | ---------------- | --------------- |
| `MD_ARG_TYPE_PERIPHERAL` | `per` tag           | `iface`          | `pp_type_t`     |
| `MD_ARG_TYPE_SCHEDULER`  | `sch` name          | `sched`          | `SC_DIR_IN/OUT` |
| `MD_ARG_TYPE_LINK`       | `<module>.<output>` | `name`           | `lk_type_t`     |
| `MD_ARG_TYPE_STRING`     | any word            | `name`           | unused          |
| `MD_ARG_TYPE_CONST`      | number, true/false  | `const_int`, `const_float` | `lk_type_t` (`LK_TYPE_INT`, `LK_TYPE_FLOAT`, `LK_TYPE_BOOL`) |

`MD_ARG_MODE_OPTIONAL` lets the line give `-` to leave the argument out; the
field of `md_arg_t` is then zero (NULL for the pointer types). `md_init()`
ignores the scheduler direction subtype and does not check the type of a
link argument; `lk_request()` does that at connect time.

`MD_OUTPUT_DECL(_name, _type)` lists outputs by position. A link names an
output `<instance>.<_name>`.

### Description

Each C file with `MD_DECL` has a description `<file>.kdl` beside it, for
host tooling: the arguments and outputs of each module type with names,
kinds, types, quantities, ranges and documentation. It is not compiled into
the firmware. The module's `.pbb` registers it with `lib.lang.moddesc.mod`,
and the build fails when a module C file has no description, or when a
description differs from `MD_DECL` in names, kinds, types, modes or counts.
See [module_descriptions.md](module_descriptions.md), which also lists the
steps to add a module.

### Init function

```c
int init(const md_decl_t *md, const char *name, md_arg_t *args);
```

`args[i]` matches argument `i` of the declaration, already parsed and
resolved. `name` is the instance name from the `mod` line, NULL for `-`.
Returns 0, or negative on error; `md_init()` then reports
`[config error]: <file>:<line>: Cannot init <type>` through
`cf_error()`. A module that logs details of its own does so before it
returns.

Typical init:

1. Allocate instance storage with `rtos_malloc`.
2. Configure interfaces (`args[n].iface`).
3. `lk_register(md, name, &storage->out, ...)`: publish outputs, one pointer
   per entry of `md->outputs`, in declaration order. Fails on a duplicate
   instance name. An unnamed instance (`name` NULL) registers nothing.
4. `lk_request(args[n].name, type, (void **) &storage->in)`: request inputs.
   Fails on a name without `<module>.<output>` form.
5. `sc_register_client(args[n].sched, init_cb, run_cb, storage)`.

An init returns negative when `lk_register()` or `lk_request()` fails.

A module that drives a schedule calls `sc_configure_source()` to set its
period and `sc_trigger()` or `sc_trigger_from_isr()` to start each run.
`motion_mpu6500.c` and `fport.c` do so from a task of their own, created with
`RTOS_TASK_MODULE`, and register no client.

### Tasks and stack allocation

`src/integration/sys_allocation.h` lists the stack size (words) and priority
of every task. The task macros of `src/integration/rtos.h` read the entries
by identifier and halt the device when a task cannot be created. Each macro
stores the task handle in `*_handle` before the task can run; `_handle` may
be NULL.

| Macro                                                          | Entry                     | Task name               |
| -------------------------------------------------------------- | ------------------------- | ----------------------- |
| `RTOS_TASK_SYSTEM(_id, _handle, _func, _storage)`              | `SYS_ALLOCATION_TASK_<id>` (`MAIN`, `LOG`, `USB`) | from the entry (`main`, `sys log`, `sys usb`) |
| `RTOS_TASK_MODULE(_id, _instance, _handle, _func, _storage)`   | `SYS_ALLOCATION_MD_<id>` (`NFCP`, `SDCARD`, `FPORT`, `MPU6500`) | `md <type> <instance>` |
| `RTOS_TASK_SCHEDULE(_name, _offset, _handle, _func, _storage)` | `SYS_ALLOCATION_SC_*`     | `sc <name>`             |

A schedule runs at priority `SYS_ALLOCATION_SC_PRIORITY_BASE` (8) plus its
offset, offset 0 to `SYS_ALLOCATION_SC_PRIORITY_COUNT - 1` (7). All schedule
tasks share `SYS_ALLOCATION_SC_STACK_WORDS`.

```c
/* src/module/rc_io/fport.c */
RTOS_TASK_MODULE(FPORT, name, &fport_if->task, fport_task, fport_if);
```

Code that runs at run time calls the `static inline` wrappers of `rtos.h`
(`rtos_task_notify()`, `rtos_task_notify_wait()`, `rtos_mutex_take()`,
`rtos_delay()`, `rtos_ms_to_ticks()`, ...) instead of FreeRTOS. Handles are
the opaque types `rtos_task_t`, `rtos_mutex_t` and `rtos_queue_t`. A driver
or ISR that calls FreeRTOS directly converts a task handle with
`rtos_freertos_task()`.

### Worked example: `src/module/math/arithmetic.c`

```c
struct arith_s { float *in[2]; float out; };

MD_DECL(add_f, arith_init_add,
    MD_DECL_ARGS(
        MD_ARG_DECL("schedule", MD_ARG_MODE_NORMAL, MD_ARG_TYPE_SCHEDULER, SC_DIR_IN),
        MD_ARG_DECL("in_1", MD_ARG_MODE_NORMAL, MD_ARG_TYPE_LINK, LK_TYPE_FLOAT),
        MD_ARG_DECL("in_2", MD_ARG_MODE_NORMAL, MD_ARG_TYPE_LINK, LK_TYPE_FLOAT)
    ),
    MD_DECL_OUTPUTS(
        MD_OUTPUT_DECL("out", LK_TYPE_FLOAT)
    )
);

/* arith_init() */
arith = rtos_malloc(sizeof(arith_t));
lk_register(md, name, &arith->out);
lk_request(args[1 + i].name, LK_TYPE_FLOAT, (void **) &arith->in[i]);
sc_register_client(args[0].sched, arith_sch_init, op, arith);

/* run: arith_sch_run_add() */
a->out = *a->in[0] + *a->in[1];
```

```mermaid
flowchart TB
  subgraph line["mod calc add_f fast gyro.gyro_x gyro.gyro_y"]
    W0["add_f"]
    W1["fast"]
    W2["gyro.gyro_x"]
    W3["gyro.gyro_y"]
  end
  W0 -->|"type name: md_init"| INIT["arith_init_add"]
  W1 -->|"args[0]: sc_get(fast)"| INIT
  W2 -->|"args[1]: lk_request"| INIT
  W3 -->|"args[2]: lk_request"| INIT
  INIT --> C1["lk_register(md, calc, #amp;out)"]
  INIT --> C2["lk_request(gyro.gyro_x, #amp;in[0])"]
  INIT --> C3["lk_request(gyro.gyro_y, #amp;in[1])"]
  INIT --> C4["sc_register_client(fast, run)"]
  subgraph st["arith_t (heap)"]
    IN0["in[0]"]
    IN1["in[1]"]
    OUT["out"]
  end
  C2 --> IN0
  C3 --> IN1
  C1 --> OUT
  IN0 -.-> G0["gyro output gyro_x"]
  IN1 -.-> G1["gyro output gyro_y"]
  OUT -.->|"published as calc.out"| PUB["calc.out"]
```

The example line is illustrative; no deployment configuration contains it.
The pure module has no peripheral argument, so it is platform independent.

### Modules on interfaces

`src/module/rc_io/servo.c` takes a PWM interface, a schedule and a float
link:

```c
MD_DECL(servo, servo_init,
    MD_DECL_ARGS(
        MD_ARG_DECL("pwm_out", MD_ARG_MODE_NORMAL, MD_ARG_TYPE_PERIPHERAL, PP_PWM),
        MD_ARG_DECL("schedule", MD_ARG_MODE_NORMAL, MD_ARG_TYPE_SCHEDULER, SC_DIR_IN),
        MD_ARG_DECL("value", MD_ARG_MODE_NORMAL, MD_ARG_TYPE_LINK, LK_TYPE_FLOAT)
    )
);
```

Its init calls `IF_PWM(args[0].iface)->configure()` with a callback that the
timer calls every cycle. The scheduler client computes `raw_value` from the
linked float; the callback copies it to the output buffer.

`src/module/sensor/motion_mpu6500.c` takes an SPI and two GPIO interfaces
and a schedule. It registers seven outputs (`gyro_x`, `gyro_y`, `gyro_z`,
`accel_x`, `accel_y`, `accel_z`, `temperature`) and starts its own task. The GPIO
edge callback of the IMU interrupt wakes the task; the task reads a sample,
writes the outputs and triggers the schedule.

Schedule sources:

| Module (`src/module/scheduler/`) | Source of the trigger                      |
| -------------------------------- | ------------------------------------------ |
| `sch_timer`                      | PWM/timer interface callback, from ISR     |
| `sch_decim`                      | client on the input schedule, every N runs |

| Module (other)                         | Source of the trigger                |
| -------------------------------------- | ------------------------------------ |
| `motion_mpu6500` (`src/module/sensor/`) | own task, after each IMU sample      |
| `fport` (`src/module/rc_io/`)           | own task, after each received frame  |

## 6. Load sequence

`main()` in `src/core/main_entry.c` starts the RTOS with the task
`main_task()` of `src/core/main.c`, which runs the sequence. The test build
leaves `main_entry.c` out: each unit test is a program with a `main()` of its
own.

```mermaid
sequenceDiagram
  participant main as main_task
  participant CF as cf_init (config)
  participant MD as md_init (module)
  participant IF as if_create (interface)
  participant SV as sc / lk
  participant ID as id (identity)
  main->>SV: lk_init, sc_init
  main->>ID: identity_init
  main->>CF: cf_init("/int/boot.cfg")
  loop each config line
    alt per line
      CF->>CF: validate, store resources in map
    else sch line
      CF->>SV: sc_define(name, priority)
      Note over SV: creates task
    else mod line
      CF->>MD: md_init(type, name, argc, args)
      MD->>MD: scan __nf_module_*
      loop each argument
        alt per arg
          MD->>IF: md_load_interface
          IF->>IF: pp_get_by_tag, alloc, rs_allocate
          IF->>IF: decl->init(iface)
        else sched arg
          MD->>SV: sc_get(name)
        else link arg
          Note over MD: keep name
        else const arg
          Note over MD: parse
        end
      end
      MD->>MD: md->init(md, name, args)
      MD->>SV: lk_register / lk_request
      MD->>SV: sc_register_client
    else inc line
      CF->>CF: queue file, read after this one
    end
    CF->>ID: identity_config_line (executed lines only)
  end
  CF-->>main: done
  main->>SV: lk_connect()
  Note over SV: every request resolved to a source pointer
  main->>SV: sc_init_clients()
  Note over SV: every sched has a period, call client init(period)
  main->>ID: identity_load_complete, identity_log
  main->>SV: sc_enable()
  Note over SV: tasks start running clients
```

`cf_process_line()` accepts these lines: `#` comment, `per`, `sch`, `mod`,
`inc`. The line buffer is a static 512 bytes; a line of more than 509 bytes
or more than 32 words is rejected. `sch <name> <n>` creates a schedule task
through `RTOS_TASK_SCHEDULE` at priority `8 + n` (`n` from 0 to 7); a
duplicate name is rejected. `inc` files go in a 16-entry queue and load one
at a time after the current file ends.

Each executed line, after its instruction succeeds, is added to the config
digest by `identity_config_line()`; comments, blank lines and the rejected line are
not ([Device identity and load status](identity.md)).

Any failure in the load path calls `cf_error()` once, which logs
`[config error]: <file>:<line>: <reason>` and records the stop as the load
status (`identity_load_stop_config()`; the first call counts). `cf_init()` stops at
the first rejected line; `main_task()` logs the identity and the load status
(`identity_log()`) and suspends itself; no schedule is enabled.

`lk_request()` stores a request. `lk_register()` stores the outputs of the
instance by name. `lk_connect()` runs after the last file and resolves each
request to a pointer into the storage of its source, so the order of `mod`
lines does not matter for links. It logs every unknown link and type mismatch
as `[link error]: ...`, records the first as the load status
(`identity_load_stop_link()`), and returns negative if any request fails, after
which `main_task()` logs the identity and suspends itself.

`sc_init_clients()` fails when a schedule has no source (`period_sec < 0`),
recorded as `identity_load_stop_clients("No period <name>")`.
A schedule gets its period from `sc_configure_source()`, called by one
module.

## 7. Run time

A schedule task blocks in `rtos_task_notify_wait()` with a 1 s timeout. A trigger
(`sc_trigger()` or `sc_trigger_from_isr()`, over `rtos_task_notify()`) sets
the execute bit. The task
then calls `run(storage)` of each registered client, in registration order.
Registration order is the order of the `mod` lines.

`sc_task()` reads `systime_get_runtime()` (32-bit, microseconds on every
target) before and after the clients of a run. Each `sc_t` holds `runs`
(saturating), and last and maximum of the execution time (from the first
run) and of the period between the starts of two runs (from the second run).
Unsigned 32-bit differences stay correct across the counter wrap for
durations below 2^32 us (about 71 minutes). The maximum is never reset.
`sc_log_timing()` copies the five fields of each schedule in a critical
section, then logs one line per schedule; `task_trace_print()` calls it
after the task table.

```mermaid
flowchart TB
  IRQ["IMU interrupt"] --> T1["mpu6500 task:<br>read sample, write outputs"]
  T1 -->|"sc_trigger(fast)"| T2["sc_task fast:<br>for each client, in mod line order"]
  T2 --> RA["run(arith storage):<br>out = *in[0] + *in[1]"]
  T2 --> RS["run(servo storage):<br>raw = f(*value)"]
  subgraph mpu["mpu6500 storage"]
    MO0["out[0] gyro"]
    MO1["out[1] gyro"]
  end
  subgraph ar["arith storage"]
    AI0["in[0]"]
    AI1["in[1]"]
    AO["out"]
  end
  subgraph sv["servo storage"]
    SVAL["value"]
    SRAW["raw_value"]
  end
  AI0 -.-> MO0
  AI1 -.-> MO1
  SVAL -.-> AO
  SRAW --> CB["timer callback:<br>copies to PWM"]
```

Solid arrows show control flow. Dotted arrows show pointer links.

A link is a `float *` in the consumer, set once by `lk_connect()` to the
address of the producer's output. A read is one
pointer dereference. No copy, lock or queue is involved. A consumer in the
same schedule reads the value its producer wrote earlier in the same cycle
if the producer registered first; otherwise it reads the previous cycle.
Consumers in another schedule read whatever value is current, unsynchronised.

Rate changes between schedules go through a module that triggers the other
schedule (`sch_decim`). It counts runs and calls `sc_trigger()` on the output
schedule. It applies no filter. `sch_decim` has a TODO to derive the output
frequency from the source.

## 8. Macro reference

| Macro                    | File                      | Purpose                                   | Arguments                                   |
| ------------------------ | ------------------------- | ----------------------------------------- | ------------------------------------------- |
| `VARSECTION_ATTR`        | `src/lib/varsection.h`    | Place a variable in a named section       | section, symbol name (ELF); section (macOS) |
| `VARSECTION_ACCESS`      | `src/lib/varsection.h`    | Declare section start and end arrays      | element type, section                       |
| `RS_DECL`                | `src/core/resource.h`     | Declare a resource                        | name, type, count, ref                      |
| `PP_TYPE_DECL`           | `src/core/peripheral.h`   | Define a peripheral type                  | name, `pp_type_t`, slot count, init, storage size |
| `PP_TYPE_EXTERN`         | `src/core/peripheral.h`   | Declare a peripheral type from another file | name                                      |
| `PP_INST_DECL`           | `src/core/peripheral.h`   | Declare a peripheral instance             | type name, tag, storage, `PP_INST_RS` list  |
| `PP_INST_RS`             | `src/core/peripheral.h`   | Allowed resource for a slot               | slot, resource tag, attr                    |
| `PP_INST_RS_TERMINATION` | `src/core/peripheral.h`   | End of the resource list                  | none                                        |
| `MD_DECL`                | `src/core/module.h`       | Declare a module type                     | name, init, args, outputs                   |
| `MD_DECL_ARGS`           | `src/core/module.h`       | Argument list                             | `MD_ARG_DECL` entries                       |
| `MD_ARG_DECL`            | `src/core/module.h`       | One argument                              | name, mode, type, subtype                   |
| `MD_DECL_OUTPUTS`        | `src/core/module.h`       | Output list                               | `MD_OUTPUT_DECL` entries                    |
| `MD_OUTPUT_DECL`         | `src/core/module.h`       | One output                                | name, `lk_type_t`                           |
| `IF_GPIO` etc.           | `src/core/interface_types.h` | Cast an interface to its type          | interface pointer                           |
| `RTOS_TASK_SYSTEM`       | `src/integration/rtos.h`  | Create a system task                      | id, handle, function, storage               |
| `RTOS_TASK_MODULE`       | `src/integration/rtos.h`  | Create the task of a module instance      | id, instance, handle, function, storage     |
| `RTOS_TASK_SCHEDULE`     | `src/integration/rtos.h`  | Create a schedule task                    | name, priority offset, handle, function, storage |
| `RTOS_ASSERT`            | `src/integration/rtos.h`  | Halt the device when the condition is false | condition                                 |

## 9. Open points in the code

- `src/lib/varsection.h`: the macOS `VARSECTION_ATTR` takes one argument, the
  callers pass two.
- `src/core/interface.c`: `if_rs_allocate()` does not release the resources it
  claimed before a failure (`TODO`).
- `src/module/scheduler/sch_decim.c`: `TODO` to determine the output
  frequency from the source.
- `src/core/module.c`: `md_init_mod()` does not check the argument count of a
  module type against `MD_MAX_ARGS`.
