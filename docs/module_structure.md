# NodeFlight module structure

The build generates the declarations of the firmware from description files
(KDL): the module types and their table from the module descriptions, the
peripheral types from the peripheral type descriptions, and the tables of
peripheral instances and resources of the chip from the hardware
description of its family. The core iterates over the tables while it reads
the configuration. Names: pp = peripheral, rs = resource, if = interface,
md = module, sc = schedule, lk = link, cf = configuration, rtos = RTOS
access (`src/integration/rtos.h`).

## 1. Parts

| Part                | Declared by                  | Lives in            |
| ------------------- | ---------------------------- | ------------------- |
| Resource            | `<family>.nfchip`, generated | table, flash        |
| Peripheral type     | `<file>.nfperiph`, generated | plain const         |
| Peripheral instance | `<family>.nfchip`, generated | table, flash        |
| Interface           | created by `if_create()`     | heap                |
| Module type         | `<file>.nfmod`, generated    | table, flash        |
| Module instance     | created by `md_init()`       | heap                |
| Schedule            | `sch` config line            | heap, FreeRTOS task |
| Link source         | `lk_register()`              | heap                |

Heap objects come from `rtos_alloc()`: zeroed memory, never freed. When the
memory does not fit, `rtos_alloc()` reports `Out of memory` with the line of
the configuration and returns -1. The caller returns its own error without a
text, and the load stops, while the stages started before run on. The compiler
rejects a call whose result is not used, also of `lk_register()`,
`lk_request()`, `map_set()`, `strops_dup()` and `capture_buffer_init()`.

A module gets its storage from the loader, and allocates in its init function
only what has a size from the configuration: before other tasks can reach the
object, and with no lock held. Only the loader allocates: the tasks of the
firmware use static memory, and those of the modules use the storage. FreeRTOS
is built without dynamic allocation, so `xTaskCreate()` or `xQueueCreate()`
does not compile. `tools/fault_tests.py` lists the modules that may allocate,
except those of the simulator, and its program ends when another task than the
loader does. It runs on the computer, so it does not cover the drivers of the
chips, of which the UART and the STM32 timer allocate in `configure()`.

```mermaid
flowchart LR
  subgraph flash["flash: declarations"]
    RS["resource_index: pin_d08"]
    PI["peripheral_index: uart3"]
    PT["uart_md_uart<br>(from uart.nfperiph)"]
    RL["rscs[]: allowed resources"]
    MD["stdout_md_stdout<br>(from stdout.nfmod)"]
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

## 2. Collection

### Tables of peripheral instances and resources

The build generates the peripheral instances and resources of the target's
chip from the hardware description of its family, see
[Hardware descriptions](hardware_descriptions.md). For each target it writes
`peripheral_index.c/.h` and `resource_index.c/.h` in
`build/<target>/.../hwdesc/`: the arrays `peripheral_index` of
`pp_inst_decl_t` and `resource_index_kinds` of `rs_kind_decl_t`, with their
lengths `peripheral_index_count` and `resource_index_kind_count`.

```mermaid
flowchart LR
  F["stm32f7xx.nfchip<br>family: pin, dma, instances<br>chip stm32f722xe: with ..."] --> RI["resource_index.c, kinds by prefix<br>[ dma: units 1, 2 of 8 | pin: units a-i of 16 ]"]
  F --> PI["peripheral_index.c, by type name<br>[ gpio_a00 | ... | spi1 | ... | tim1_ch1 | ... | uart1 | ... | usb_vcp ]"]
  T["uart.nfperiph, timer.nfperiph, ...<br>peripheral types"] --> PI
  RI --> RD["src/core/resource.c"]
  PI --> PD["src/core/peripheral.c"]
```

The kinds are sorted by prefix, the instances by the name of their type
and then in the order of the description. `rs_get_by_index()` numbers the
resources kind by kind, in the order of their names.

From the same description the build writes `memory.ld` for an STM32 or nRF52 target:
the `MEMORY` block of the chip, from the `flash` and `ram` nodes of its chip
node, read by the link before `src/platform/cortex_m/linker/cortex_m.ld`. The
region `FLASH_L1CONF` of the internal disk `/int` is the last flash sector, or
the sectors of the size `l1conf` of the `flash` node. An RP2350 target gets
`memory.ld` as well, read before `src/platform/rp2350/linker/RP2350.ld`.

### Table of module types

The build generates the declarations of the module types from the module
descriptions, see [Modules](#5-modules). For each target it writes
`module_index.c` and `module_index.h` in `build/<target>/.../moddesc/`: the
array `module_index` of pointers to the `md_decl_t` of every module type of
the target, sorted by name, and its length `module_index_count`.

```mermaid
flowchart LR
  A["arithmetic.nfmod<br>module add_f"] --> SA["arithmetic_md.c<br>arithmetic_md_add_f"]
  B["servo.nfmod<br>module servo"] --> SB["servo_md.c<br>servo_md_servo"]
  C["stdout.nfmod<br>module stdout"] --> SC["stdout_md.c<br>stdout_md_stdout"]
  A --> IDX["module_index.c, sorted by name<br>[ &arithmetic_md_add_f | ... | &servo_md_servo | &stdout_md_stdout | ... ]"]
  B --> IDX
  C --> IDX
  IDX --> RD["src/core/module.c<br>for (i = 0; i < module_index_count; i++)"]
```

The NFCP capability class numbers the module types by their position in
`module_index`.

### Access

| Table           | Element type    | Accessors                                 |
| --------------- | --------------- | ----------------------------------------- |
| `module_index`  | `md_decl_t *`   | `md_init`, `md_get_decl_by_id/_count`     |
| `peripheral_index` | `pp_inst_decl_t` | `pp_get_by_tag`, `pp_get_by_index/_count` |
| `resource_index_kinds` | `rs_kind_decl_t` | `rs_get_by_index/_count`, `rs_get_name`, `rs_get_place` |

All lookups are linear scans that compare names with `strops_cmp`; a
resource name is formatted from its kind and number (`rs_get_name()`).

## 3. Resources and peripherals

### Resource

A resource is a hardware item that interfaces claim: a pin or a DMA stream.
It is an `rs_id_t`, passed by value: `kind`, `RS_TYPE_PIN` or
`RS_TYPE_DMA`, which the CAP class reports as the type, and `num`, the
number of the resource in its kind, a `uint16_t`, `RS_NUM_NONE` for
`pin_none` and `dma_none`. Its place is the position of its unit (port, DMA
controller) in the family and its member in the unit; a driver takes them
from `rs_get_place()`, through `if_rs_get_place()` of a slot, and does not
decode `num`. Each resource is claimed once; `pin_none` and `dma_none` any
number of times (`rs_get_count_avail()` `RS_COUNT_INF`). The hardware
description declares the resources of a family by kind, unit by unit, and
a chip selects its units:

```kdl
// src/platform/stm32f7xx/stm32f7xx.nfchip, trimmed
family stm32f7xx {
    pin name="pin_{unit}{member:02}" {
        units "a" "b" "c" "d" "e" "f" "g" "h" "i" "j" "k" members=16
    }
    dma name="dma_{unit}_{member}" {
        units "1" "2" members=8
    }
    ...
}
chip stm32f722xe family=stm32f7xx {
    with pin a b c d e f g h i
    with dma 1 2
    ...
}
```

```c
/* resource_index.c, generated, trimmed */
static const rs_unit_decl_t resource_index_pin_units[] = {
    { .num_base = 0, .members = 16, .index = 0, .name = 'a' },
    ...
};

const rs_kind_decl_t resource_index_kinds[] = {
    /* dma_1_0 .. dma_2_7, dma_none: 17 resources */
    { .prefix = "dma", .kind = RS_TYPE_DMA, .member_sep = '_', .member_digits = 1, .unit_count = 2, .units = resource_index_dma_units, .bit_base = 0 },
    /* pin_a00 .. pin_i15, pin_none: 145 resources */
    { .prefix = "pin", .kind = RS_TYPE_PIN, .member_sep = 0, .member_digits = 2, .unit_count = 9, .units = resource_index_pin_units, .bit_base = 16 },
};
```

A kind describes the names of its resources and its units on the chip;
`rs_get_name()` makes `pin_a07` of `{ 7, RS_TYPE_PIN }`
([Hardware descriptions](hardware_descriptions.md#resource-table)).
`rs_allocate()` sets the bit of the resource in a static bitmap and fails
when it is set; `rs_release()` clears it.

### Peripheral type: `<file>.nfperiph`

The build generates the `pp_decl_t` of each peripheral type from the
description beside its driver, see
[peripheral_descriptions.md](peripheral_descriptions.md). It is a plain
const, referred to by the instances. `type` is `pp_type_t` (`PP_GPIO`, `PP_SERIAL`, `PP_PWM`,
`PP_SPI`) and names the access method, not the hardware. `num_rscs` is the
number of resource slots, one per `arg` of the description; a `per` line
gives one resource per slot, in slot order. Slots are numbered from 0, the
`arg_nr` of `pp_inst_rs_t`; the generated header names them
(`UART_ARG_PIN_TX`). `init` is called on the new interface. `storage_size`
is the size of the interface struct `<file>_if_t`, which starts with the
`if_*_t` header and is defined in `<file>.h`.

```kdl
// src/platform/stm32/peripheral/uart.nfperiph, trimmed
peripheral uart type=serial {
    doc "UART or USART of the STM32, ..."
    arg pin_tx kind=pin {
        doc "TX pin, or `pin_none` for no transmission."
    }
    arg pin_rx kind=pin { ... }
    arg dma_tx kind=dma { ... }
    arg dma_rx kind=dma { ... }
}
```

```c
/* uart_md.c, generated */
const pp_decl_t uart_md_uart = {
    .name = "uart",
    .type = PP_SERIAL,
    .num_rscs = 4,
    .init = uart_init,
    .storage_size = sizeof(uart_if_t)
};
```

A type without resources has no `arg`, and 0 as `num_rscs`. The driver
header `<file>.h` includes `<file>_md.h`, so the generated
`peripheral_index.c`, which includes it, sees the declaration and the slot
names.

### Peripheral instance

The hardware description of the family declares each instance under its
peripheral type, and each chip lists the instances it has. An instance has
a `tag`, the hardware name that `per` lines use, and a pointer `storage` to
platform data, built by the driver macro `<TYPE>_DEF` from the arguments
after the tag (`UART_DEF(UART4, 3)`); the type's init reads it through
`peripheral->storage`. Each child is an option, a `pp_inst_rs_t` (`attr`,
`num`, `kind`, `arg_nr`): a resource that the slot of its name accepts, with an
attribute. The STM32 code uses the attribute of a pin as the alternate
function number (`rs->opt->attr & 0x0f` in
`src/platform/stm32/resource/gpio.c`), and of a DMA stream as the channel.
The RP2350 code uses the attribute of a pin as the function select, and of a
DMA channel as the transfer request.

```kdl
// src/platform/stm32f7xx/stm32f7xx.nfchip, trimmed
uart uart4 UART4 3 {
    pin_tx pin_none
    pin_tx pin_a00 af=8
    pin_tx pin_c10 af=8
    pin_rx pin_a01 af=8
    dma_tx dma_1_4 channel=4
    dma_rx dma_1_2 channel=4
}
```

```c
/* peripheral_index.c, generated, trimmed */
static const pp_inst_rs_t peripheral_index_uart4_rscs[] = {
    { .attr = 0, .num = RS_NUM_NONE, .kind = RS_TYPE_PIN, .arg_nr = UART_ARG_PIN_TX }, /* pin_none */
    { .attr = 8, .num = 0, .kind = RS_TYPE_PIN, .arg_nr = UART_ARG_PIN_TX }, /* pin_a00 */
    ...
};

const pp_inst_decl_t peripheral_index[] = {
    ...
    { .decl = &uart_md_uart, .tag = "uart4", .rscs = peripheral_index_uart4_rscs, .storage = UART_DEF(UART4, 3), .num_rscs_opts = 13 },
    ...
};
```

Native build example, no resources:

```kdl
// src/platform/native/native.nfchip; the type is described in host_stdio.nfperiph
family native {
    host_stdio host_stdio
}
```

```mermaid
flowchart LR
  subgraph inst["peripheral_index: uart4"]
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
  DECL --> PD["uart_md_uart<br>SERIAL, uart_init, size,<br>4 slots"]
  ST --> UD["UART_DEF(...)"]
  R0a --> X0["resource pin_none (inf)"]
  R0b --> X1["resource pin_a00 (1)"]
  R0c --> X2["resource pin_c10 (1)"]
  R1 --> X3["resource pin_a01"]
  R2 --> X4["resource dma_1_4 (1)"]
  R3 --> X5["resource dma_1_2"]
```

Claiming: a `per` line gives one resource per slot, in slot order.
`cf_process_per()` rejects an unknown peripheral, a word count other than
the slot count, and a resource that is no option of its slot
(`pp_get_rs_by_tag(peripheral, slot, tag)`, which compares the name of
each option of the slot with the tag). `if_rs_allocate()` repeats the
lookup when the interface is created, keeps the option of each slot in
`if_rs_t`, and calls `rs_allocate()` for each resource. The same pin or instance in two
`per` lines is legal until both interfaces are created.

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
  W2 --> M2["peripheral instance tag"]
  W3 --> M3["one resource per slot:<br>tx, rx, dma_tx, dma_rx"]
```

`md_load_interface(tag, type)` in `src/core/module.c` fetches the stored
words with `cf_get_pp_config(tag)`, rejects an unknown tag, and calls
`if_create(argc, argv, type)` with the argument's subtype as `type`:

1. `pp_get_by_tag(argv[0])` finds the instance declaration.
2. The peripheral type is checked against `type` when not `PP_NONE`, and the
   instance against the interfaces created before.
3. `rtos_alloc()` takes one block for the interface struct
   (`decl->storage_size`) and the resources behind it.
4. `if_rs_allocate()` resolves and claims the resources, stores them in
   `iface->rscs`.
5. `decl->init(iface)` fills in the function pointers.

A peripheral instance has one interface. A second module that names the same
tag, or another tag of the same instance, fails with `Peripheral busy`. This
holds for every type: a pin has a `gpio` instance of its own.

```c
/* src/core/interface.h */
struct if_header_s {
    const pp_inst_decl_t *peripheral;
    if_rs_t *rscs;           /* resources in use */
    const if_header_t *next; /* the interface created before this one */
};
```

Each type in `src/core/interface_types.h` starts with `if_header_t header`.
A pointer to any interface casts to `if_header_t *`. Modules cast to the
specific type with `IF_PWM()`, `IF_SPI()`, `IF_GPIO()`, `IF_SERIAL()`.

| `pp_type_t`  | Struct        | Functions                                      |
| ------------ | ------------- | ---------------------------------------------- |
| `PP_GPIO`    | `if_gpio_t`   | `configure`, `set_value`, `get_value`          |
| `PP_SERIAL`  | `if_serial_t` | `configure`, `tx_write`, `tx_wait_done`, `rx_read`, `get_rx_lost` |
| `PP_PWM`     | `if_pwm_t`    | `configure` (cyclic with a callback, bursts, or bursts with capture), `get_period_ticks`, `get_period_sec`, `send` (burst), `receive` (capture), `hold_low` (for a fault handler) |
| `PP_SPI`     | `if_spi_t`    | `configure`, `transfer`                        |

`transfer` of an SPI returns 0, or -1 for a transfer that ended early: a bus
error of the DMA, or on the RP2350 an overrun of the receive FIFO. The received
bytes are undefined then. A caller that ignores the result does not build.

`if_create()` returns NULL on failure after reporting the reason with
`cf_error()`: an unknown peripheral, a type mismatch, an instance in use, a
resource that does not fit its slot, a resource in use, or a failing `init`. A resource count
other than the slot count returns NULL without a report; `cf_process_per()`
rejects such a line before.
The resources claimed before the failure are released; the memory is not.

## 5. Modules

### Declaration

A module C file `<file>.c` has its description `<file>.nfmod` beside it: the
module types of the file, with their arguments and outputs. The build
generates from it, in the object directory:

- `<file>_md.c`: one `const md_decl_t <file>_md_<module>` per module type,
  with its argument and output arrays;
- `<file>_md.h`: declares those, the init function of each module type,
  and the index of each argument in `args[]`.

The `md_decl_t` holds the type name of `mod` lines, the arguments
(`md_arg_decl_t`: name, mode, type, subtype; the array ends with a zero
entry), the outputs (`lk_named_type_t`, ending with `LK_NULL_TYPE`) and the
init function. `args` is NULL for a module without arguments, `outputs` for
a module without outputs (`servo`). A `mod` line gives one word per
argument, in declaration order, and the remaining words for a list at the end; another word
count rejects the line. The configuration does not read `_name`; the NFCP capability class
(`src/module/nfcp/nfcp_cls_cap.c`) reports it to the host, which maps names
to positions. `md_init()` passes the arguments to the init function in
declaration order, in an array of `MD_MAX_ARGS` (16). `moddesc` rejects a
module description with more arguments, and writes `MD_MAX_ARGS` to
`module_index.h`.

| Type                     | Word                | `md_arg_t` field | Subtype         |
| ------------------------ | ------------------- | ---------------- | --------------- |
| `MD_ARG_TYPE_PERIPHERAL` | `per` tag           | `iface`          | `pp_type_t`     |
| `MD_ARG_TYPE_SCHEDULER`  | `sch` name          | `sched`          | `SC_DIR_IN/OUT` |
| `MD_ARG_TYPE_LINK`       | `<module>.<output>` | `name`           | `lk_type_t`     |
| `MD_ARG_TYPE_STRING`     | any word            | `name`           | unused          |
| `MD_ARG_TYPE_CONST`      | number, true/false  | `const_int`, `const_float` | `lk_type_t` (`LK_TYPE_INT`, `LK_TYPE_FLOAT`, `LK_TYPE_BOOL`) |

`MD_ARG_MODE_OPTIONAL` (`optional=#true`) lets the line give `-` to leave the argument out; the
field of `md_arg_t` is then zero (NULL for the pointer types). `md_init()`
ignores the scheduler direction subtype and does not check the type of a
link argument; `lk_request()` does that at connect time.

`MD_ARG_MODE_LIST` (`list=0`) and `MD_ARG_MODE_LIST_NONEMPTY` (`list=1`), only of
the last argument and a link, take the remaining words of the line, zero or more
and one or more. `md_init()` allocates a `md_list_t` behind the
storage of the instance, with the count and a pointer per input, and requests the
links itself. The module gets it in the field `list` of `md_arg_t` and keeps the
pointer; the pointers to the inputs are set before the first run.

Outputs are listed by position. A link names an output
`<instance>.<name>`.

### Description

The description also gives quantities, ranges, defaults and documentation,
for host tooling; those are not compiled into the firmware. The module's
`.pbb` registers it with `lib.lang.moddesc.mod`. See
[Module description format](module_description_format.md) for the format,
the mapping to C and the steps to add a module, and
[NodeFlight modules](module_descriptions.md) for the module types and their
arguments and outputs.

### Init function

```c
/* src/core/module.h */
typedef int md_init_t(const md_decl_t *md, const char *name, md_arg_t *args, void *storage);

/* <file>_md.h, generated: the init function of module type <module> */
md_init_t <file>_<module>_init;      /* add_f in arithmetic.c: arithmetic_add_f_init */
md_init_t <file>_init;               /* a module named as its file: sch_decim_init */

/* the size of its storage, by the same name */
extern const uint32_t <file>_<module>_storage_size;
```

The generated declaration refers to the init function by this name, and
`<file>.c` defines it, not `static`. `<file>.c` includes `<file>_md.h`, so the
compiler checks the signature.

`args[i]` matches argument `i` of the declaration, already parsed and
resolved. `<file>_md.h` defines the index of each argument:
`<FILE>_<MODULE>_ARG_<NAME>`, or `<FILE>_ARG_<NAME>` for a module named as
its file (`SCH_DECIM_ARG_SCHEDULE_IN`, `ARITHMETIC_ADD_F_ARG_IN`). `name` is the instance name from the `mod` line, NULL for `-`, and stays valid.
The strings in `args` are valid only during the init function.
Returns 0, or negative on error; `md_init()` then reports
`[config error]: <file>:<line>: Cannot init <type>` through
`cf_error()`. A module that logs details of its own does so before it
returns.

`storage` is the memory of the instance, zeroed and never freed. The module
declares its type before the init function, with the name of the function
without `_init`:

```c
/* src/module/rc_io/servo.c */
MD_STORAGE(servo, servo_t);
```

A module type without storage has the line `MD_NO_STORAGE(<name>);` instead,
and gets NULL. A module without either line fails the link. `md_init()`
allocates the storage before it reads the arguments: a line that does not fit
stops the load, and has claimed no peripheral.

Typical init:

1. Take `storage` as the struct of the instance.
2. Configure interfaces (`args[<FILE>_ARG_<NAME>].iface`).
3. `lk_register(md, name, &storage->out, ...)`: publish outputs, one pointer
   per entry of `md->outputs`, in declaration order. Fails on a duplicate
   instance name. An unnamed instance (`name` NULL) registers nothing.
4. `lk_request(args[...].name, type, (void **) &storage->in)`: request inputs.
   Fails on a name without `<module>.<output>` form.
5. `sc_register_client(args[...].sched, &storage->client, init_cb, run_cb,
   storage)`, with a field `sc_client_t client` in the struct: the entry in the
   schedule.

An init returns negative when `lk_register()` or `lk_request()` fails.

A module whose hardware runs on without the firmware, such as a timer that
repeats a pulse, registers a [fault handler](#fault-handlers) after step 2.

A module that drives a schedule calls `sc_configure_source()` to set its
period and `sc_trigger()` or `sc_trigger_from_isr()` to start each run.
`mpu6x00.c`, `crsf.c` and `fport.c` do so from a task of their own, created with
`RTOS_TASK_MODULE`, and register no client.

### Tasks and stack allocation

`src/integration/sys_allocation.h` lists the stack size (words) and priority
of every task. The task macros of `src/integration/rtos.h` read the entries
by identifier. Each macro stores the task handle in `*_handle` before the
task can run; `_handle` may be NULL. `_memory` points to the control block and
the stack, a field of the storage of type `RTOS_TASK_MEMORY_MODULE(_id)` for a
module, so the creation cannot fail. The memory of a system task is static.

| Macro                                                                   | Entry                     | Task name               |
| ----------------------------------------------------------------------- | ------------------------- | ----------------------- |
| `RTOS_TASK_SYSTEM(_id, _handle, _func, _storage)`                       | `SYS_ALLOCATION_TASK_<id>` (`MAIN`, `LOG`, `USB`, `SIM`) | from the entry (`main`, `sys log`, `sys usb`, `sys sim`) |
| `RTOS_TASK_MODULE(_id, _instance, _handle, _memory, _func, _storage)`   | `SYS_ALLOCATION_MD_<id>` (`NFCP`, `MONITOR`, `RECORDER`, `SDCARD`, `CRSF`, `FPORT`, `MPU6X00`) | `md <type> <instance>`  |
| `RTOS_TASK_SCHEDULE(_name, _offset, _handle, _memory, _func, _storage)` | `SYS_ALLOCATION_SC_*`     | `sc <name>`             |

A schedule runs at priority `SYS_ALLOCATION_SC_PRIORITY_BASE` (8) plus its
offset, offset 0 to `SYS_ALLOCATION_SC_PRIORITY_COUNT - 1` (7). All schedule
tasks share `SYS_ALLOCATION_SC_STACK_WORDS`.

```c
/* src/module/rc_io/fport.c */
RTOS_TASK_MODULE(FPORT, name, &fport_if->task, &fport_if->task_memory, fport_task, fport_if);
```

Code that runs at run time calls the `static inline` wrappers of `rtos.h`
(`rtos_task_notify()`, `rtos_task_notify_wait()`, `rtos_mutex_take()`,
`rtos_delay()`, `rtos_ms_to_ticks()`, ...) instead of FreeRTOS. A mutex
(`rtos_mutex_t`) or a queue (`rtos_queue_t` and room for its items) is a field
of the storage, set up by `rtos_mutex_init()` or `rtos_queue_init()`. A task
handle is a pointer to the opaque type `rtos_task_t`; a driver or ISR that
calls FreeRTOS directly converts it with `rtos_freertos_task()`.

### Worked example: `src/module/math/arithmetic.c`

```kdl
// src/module/math/arithmetic.nfmod, without the docs
module sub_f {
    arg schedule kind=scheduler dir=in
    arg pos kind=link type=float quantity="x"
    arg neg kind=link type=float quantity="x"
    output out type=float quantity="x"
}
```

```c
/* arithmetic_md.c, generated */
static const md_arg_decl_t arithmetic_md_sub_f_args[] = {
    { .name = "schedule", .mode = MD_ARG_MODE_NORMAL, .type = MD_ARG_TYPE_SCHEDULER, .subtype = SC_DIR_IN },
    { .name = "pos", .mode = MD_ARG_MODE_NORMAL, .type = MD_ARG_TYPE_LINK, .subtype = LK_TYPE_FLOAT },
    { .name = "neg", .mode = MD_ARG_MODE_NORMAL, .type = MD_ARG_TYPE_LINK, .subtype = LK_TYPE_FLOAT },
    { 0 }
};
static const lk_named_type_t arithmetic_md_sub_f_outputs[] = {
    { .name = "out", .type = LK_TYPE_FLOAT },
    LK_NULL_TYPE
};
const md_decl_t arithmetic_md_sub_f = {
    .name = "sub_f",
    .args = arithmetic_md_sub_f_args,
    .outputs = arithmetic_md_sub_f_outputs,
    .init = arithmetic_sub_f_init,
    .storage_size = &arithmetic_sub_f_storage_size
};
```

```c
/* arithmetic.c */
struct arith_s { sc_client_t client; float *in[2]; float out; };

MD_STORAGE(arithmetic_sub_f, arith_t);

/* arith_init(), shared by the operations with one or two operands, which have the arguments of sub_f */
arith_t *arith = storage;
lk_register(md, name, &arith->out);
lk_request(args[ARITHMETIC_SUB_F_ARG_POS + i].name, LK_TYPE_FLOAT, (void **) &arith->in[i]);
sc_register_client(args[ARITHMETIC_SUB_F_ARG_SCHEDULE].sched, &arith->client, arith_sch_init, op, arith);

/* run: arith_sch_run_sub() */
a->out = *a->in[0] - *a->in[1];
```

```mermaid
flowchart TB
  subgraph line["mod calc sub_f fast gyro.gyro_x gyro.gyro_y"]
    W0["sub_f"]
    W1["fast"]
    W2["gyro.gyro_x"]
    W3["gyro.gyro_y"]
  end
  W0 -->|"type name: md_init"| INIT["arithmetic_sub_f_init"]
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

```kdl
// src/module/rc_io/servo.nfmod, without the docs
module servo {
    arg pwm_out kind=peripheral type=pwm
    arg schedule kind=scheduler dir=in
    arg value kind=link type=float quantity="1" min=-1.0 max=1.0
}
```

Its init `servo_init()` calls `IF_PWM(args[SERVO_ARG_PWM_OUT].iface)->configure()` with a callback that the
timer calls every cycle. The scheduler client computes `raw_value` from the
linked float; the callback copies it to the output buffer.

The modules `motion_mpu6500` and `motion_mpu6000` share
`src/module/sensor/mpu6x00.c`; each gives it a constant table of its chip. An
instance takes an SPI and two GPIO interfaces and a schedule. It registers seven outputs (`gyro_x`, `gyro_y`, `gyro_z`,
`accel_x`, `accel_y`, `accel_z`, `temperature`) and starts its own task. The GPIO
edge callback of the IMU interrupt wakes the task; the task reads a sample,
writes the outputs and triggers the schedule. After a failed SPI transfer it
does neither: the schedule does not run, and the outputs keep the last good
sample. The IMU holds its interrupt line low until a read, so a new edge may not
come: the task then starts the next transfer after 2 ms, by the level of the line.

Schedule sources:

| Module (`src/module/scheduler/`) | Source of the trigger                      |
| -------------------------------- | ------------------------------------------ |
| `sch_timer`                      | PWM/timer interface callback, from ISR     |
| `sch_decim`                      | client on the input schedule, every N runs |

`sch_monitor` in the same folder is no source. It is a client of two schedules:
on the monitored one it notes the time of the run, on the other one it checks
the age of that time.

| Module (other)                         | Source of the trigger                |
| -------------------------------------- | ------------------------------------ |
| `motion_mpu6500`, `motion_mpu6000` (`src/module/sensor/`) | own task, after each IMU sample |
| `fport` (`src/module/rc_io/`)           | own task, after each received frame  |
| `crsf` (`src/module/rc_io/`)            | own task, after each channel frame   |
| `sch_sim` (`src/module/sim/`, native only) | driver task of the simulation, in simulated time |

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
  main->>CF: cf_init("/int/boot.nfnet")
  loop each config line
    alt per line
      CF->>CF: validate, store resources in map
    else sch line
      CF->>SV: sc_define(name, priority)
      Note over SV: creates task
    else mod line
      CF->>MD: md_init(type, name, argc, args)
      MD->>MD: scan module_index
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
      MD->>MD: md->init(md, name, args, storage)
      MD->>SV: lk_register / lk_request
      MD->>SV: sc_register_client
    else inc line
      CF->>CF: queue file, read after this one
    else begin line
      CF->>CF: check name and version, open stage
    else end line
      CF->>CF: close stage
    end
    CF->>ID: identity_config_line (executed lines only)
    opt end line
      CF->>SV: lk_connect()
      Note over SV: requests of the stage resolved to source pointers
      CF->>SV: sc_start()
      Note over SV: new scheds have a period, call client init(period), tasks run the clients
      CF->>ID: identity_stage_started
    end
  end
  CF->>ID: identity_load_complete
  CF-->>main: done
  main->>ID: identity_log
```

`cf_process_line()` accepts these lines: `#` comment, `begin`, `end`, `inc`
outside of a stage, `per`, `sch`, `mod`, `var` inside. The loader keeps its
position as a tagged union: outside of a stage, or in a stage with its name
and the line of its `begin`. The line buffer is a static 512 bytes; a line of more than 509 bytes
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
(`identity_log()`) and suspends itself; the schedules of the stages started
before keep running.

`lk_request()` stores a request. `lk_register()` stores the outputs of the
instance by name. `lk_connect()` runs at the `end` of each stage and resolves
each request made since its last call to a pointer into the storage of its
source, so the order of `mod` lines within a stage does not matter for links,
and a link reaches the outputs of earlier stages. It logs every unknown link
and type mismatch as `[link error]: ...`, writes the first as the reason, and
returns negative if any request fails; `cf_init()` records the reason as the
load status (`identity_load_stop_link()`), after the parameters are fixed.
`lk_find()` looks up an output or a parameter by name for links chosen at run
time, once the load has ended.

`sc_start()` fails, before any client initializes, when a schedule defined
since the last start has no source (`period_sec < 0`); `cf_init()` records
`identity_load_stop_clients("No period <name>")`. It fails in the same way
when a client rejects the period: a module sets a check with
`sc_set_client_check()` for a constant whose limits depend on the period, as
the source of the schedule can come after its `mod` line. Otherwise it initializes
every client not initialized before, also those of a later stage in a running
schedule, and marks the new schedules started. A schedule task runs only when
its schedule is started, and only the first `clients_initialized` clients: the
count rises after a client is initialized, so a client of a stage that fails
never runs. A client is complete before it is linked in at the end of the list,
behind a compiler barrier, as the task walks the list without the mutex.
A schedule gets its period from `sc_configure_source()`, called by one
module.

## 7. Run time

A schedule task blocks in `rtos_task_notify_wait()` with a 1 s timeout. A trigger
(`sc_trigger()` or `sc_trigger_from_isr()`, over `rtos_task_notify()`) sets
the execute bit. The task
then calls `run(storage)` of each registered client, in registration order.
Registration order is the order of the `mod` lines. The taps of the schedule
run after the last client.

A tap (`sc_tap_t`, `sc_add_tap()`, `sc_remove_tap()`) observes the runs of a
schedule from outside the configuration. The caller owns the tap, and adds,
removes and moves it to another schedule at run time without an allocation.
The schedule task walks the taps without a lock, so a tap never blocks, and
the task that adds or removes one runs below the priority of every schedule:
it does not run during a walk. A client of the schedule may add and remove taps
too, as it runs before the walk. `src/core/capture.c` samples values
into a ring from a tap. The module `monitor` (`src/module/nfcp/nfcp_monitor.c`)
sends the samples over NFCP, from a task at the priority of `nfcp`. The module
`recorder` (`src/module/record/recorder.c`) starts and stops its capture in a
client of the schedule, at the run that sees its `run` link change, and writes
the samples to a file from a task above `nfcp`.

A file on a disk is written only between `disk_file_open()` and
`disk_file_close()` (`src/core/disk_file.c`), which keep it in a list of the
files open for writing. `disk_file_open()`, `disk_file_remove()` and
`disk_file_rename()` refuse a file of the list with `FR_LOCKED`; NFCP `FILE`
answers `BUSY`. FatFs without `FF_FS_LOCK` does not check this itself. The list
compares directory entries, as a file has several names (letter case, 8.3 name).
The owner of the file provides the list node, so opening allocates nothing. One
mutex covers the check and the FatFs calls that depend on it. It is taken before
the mutex of a volume, and never in a task of a schedule or above.

### Log

`log_println()` never waits. It drops the line if the queue of 8 lines is full,
and counts it in `logs_dropped`. The log task writes `... dropped <n> messages`
at most once per full queue, and within 1 s when no line follows.

`log_synced_println()` and `log_synced_finish_line()` wait for room, as long as
an output of the log takes. Only the task `main` calls them, which no schedule
waits for: the loader, with the init functions and the `configure()` of the
drivers that it calls, and then the table of the tasks. Code that also runs in
another task, or in the init or the run of a schedule client, uses
`log_println()`.

### Fault handlers

A module that needs a safe state when the firmware halts registers a function
with `fault_register_handler()` (`src/core/fault.h`). The module decides what is
safe: to hold a position can be, as well as to switch an output off. The core
keeps up to 16 handlers in a table, and a further one stops the load with
`Fault handlers >16`. `servo` registers one, which holds its pin low.

```mermaid
flowchart TB
  A["RTOS_ASSERT, stack overflow:<br>bkpt 255"] --> HF["HardFault_Handler"]
  B["BusFault, UsageFault,<br>not enabled"] --> HF
  M["MemManage_Handler (STM32F7)"] --> P
  HF --> P["fault_irq_prepare():<br>masks the interrupts,<br>sets up a stack of its own"]
  P -->|"exception return"| H["fault_irq_halt(), in Thread mode:<br>next handler that has not been called"]
  H -->|"fault in a handler"| HF
  H -->|"all called"| E["endless loop"]
```

`src/platform/cortex_m/fault_irq.c` runs the handlers after it has left the
exception. A second fault inside `HardFault_Handler` would lock the core up, and
timers and DMA would run on. In Thread mode it is a new HardFault, and the
handlers that are left still run. No handler runs twice. The rules for a handler
are in `src/core/fault.h`: no kernel, no lock, no memory allocation, no log, and
an end in a bounded time.

| Halt                                                     | Handlers run                                        |
| -------------------------------------------------------- | --------------------------------------------------- |
| HardFault, MemManage, BusFault, UsageFault               | Yes                                                 |
| `RTOS_ASSERT`, assert of FreeRTOS, stack overflow        | Yes, over `bkpt 255`, which is a HardFault          |
| The same with a debugger connected                       | No: the core stops at the `bkpt`                    |
| Interrupt without a handler, NMI (`Default_Handler`)     | No                                                  |
| Out of memory, or another error of the load              | No: the load stops, and the stages before run on    |
| Endless loop in a task or an interrupt                   | No: nothing detects it                              |
| Native target                                            | No: a failed assert ends the process                |

`fault_irq_first` holds the exception, its EXC_RETURN and the main stack pointer
of the first fault, for a debugger.

### Model time and RTOS time

The firmware has two clocks. No value of one is a value of the other, and the
compiler refuses to mix them: a model time is a struct, a number of ticks an
integer.

| | Model time | RTOS time |
| --- | --- | --- |
| Interface | `src/core/model_time.h` | `src/integration/rtos.h`, which includes `rtos_time.h` |
| Type | `model_time_t`, 64-bit microseconds | `rtos_tick_t`, and microseconds in 32 bits |
| On a board | The microsecond counter of the chip | The tick of FreeRTOS, and the microsecond counter |
| In a simulation | Set by the simulation, stands still during a run | The clock of the build machine |
| Used for | When a schedule runs, its period, time stamps of samples, all that a module calculates from time, permits to arm, heartbeats | Waits and timeouts of tasks, delays for hardware, execution times and load, times in the log |

A simulation can only speed up what follows the model time. A module that
measures time from run to run takes `model_time_now()`. With `rtos_tick_count()`
it would compile, and give results in a simulation that depend on the speed of
the build machine.

Hardware that needs a delay shorter than a tick takes `rtos_busy_wait_us()`; a
loop on the model time never ends in a simulation. No module includes
`systime.h`, the counter of the chip that both clocks are read from.

### Timing of a schedule

`sc_task()` reads the model time and the RTOS time before the clients of a run,
and the RTOS time after its taps. Each `sc_t` holds `runs`
(saturating), and last and maximum of the execution time (from the first
run) and of the period between the starts of two runs (from the second run).
Unsigned 32-bit differences stay correct across the counter wrap for
durations below 2^32 us (about 71 minutes). The maximum is never reset.
`sc_log_timing()` copies the five fields of each schedule in a critical
section, then logs one line per schedule; `task_trace_print()` calls it
after the task table.

```mermaid
flowchart TB
  IRQ["IMU interrupt"] --> T1["mpu6x00 task:<br>read sample, write outputs"]
  T1 -->|"sc_trigger(fast)"| T2["sc_task fast:<br>for each client, in mod line order,<br>then each tap"]
  T2 --> RA["run(arith storage):<br>out = *in[0] + *in[1]"]
  T2 --> RS["run(servo storage):<br>raw = f(*value)"]
  subgraph mpu["mpu6x00 storage"]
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

A link is a `float *` in the consumer, set once by `lk_connect()`, at the
`end` of its stage, to the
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
| `UART_DEF` etc.          | `src/platform/<arch>/peripheral/*.h` | Constant definition of an instance, its `storage` | by driver                 |
| `IF_GPIO` etc.           | `src/core/interface_types.h` | Cast an interface to its type          | interface pointer                           |
| `RTOS_TASK_SYSTEM`       | `src/integration/rtos.h`  | Create a system task                      | id, handle, function, storage               |
| `RTOS_TASK_MODULE`       | `src/integration/rtos.h`  | Create the task of a module instance      | id, instance, handle, memory, function, storage |
| `RTOS_TASK_SCHEDULE`     | `src/integration/rtos.h`  | Create a schedule task                    | name, priority offset, handle, memory, function, storage |
| `RTOS_ASSERT`            | `src/integration/rtos.h`  | Halt the device when the condition is false | condition                                 |

## 9. Open points in the code

- `src/module/scheduler/sch_decim.c`: `TODO` to determine the output
  frequency from the source.
