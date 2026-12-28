# NodeFlight hardware descriptions

Each family of chips has one hardware description: `stm32f7xx.nfchip` describes
the STM32F7 chips, `rp2350.nfchip` the RP2350 chips, `native.nfchip` the host
of the native target. A description gives the resources of the family (pins,
DMA streams), every peripheral instance of every chip of the family with the
resources each of its arguments accepts, and one node per chip that lists what
the chip has and, in a family that runs from flash, its flash and RAM.

The descriptions are the source of the peripheral instances, the resources
and the memory map of the firmware: the build generates the tables and the
`MEMORY` block of the linker script of the chip of each target from them (see
[Generated files](#generated-files)). The peripheral types of the
instances are described beside their drivers, see
[Peripheral type descriptions](peripheral_descriptions.md); the module types
in [Module description format](module_description_format.md). The
[catalog](catalog.md) of a deployment holds a copy of the description of its
family.

| Family      | Description                              | Chips                      |
| ----------- | ---------------------------------------- | -------------------------- |
| `stm32f4xx` | `src/platform/stm32f4xx/stm32f4xx.nfchip`   | `stm32f405xg`, `stm32f411xe`, `stm32f446xe` |
| `stm32f7xx` | `src/platform/stm32f7xx/stm32f7xx.nfchip`   | `stm32f722xe`, `stm32f745xg`, `stm32f746xg`, `stm32f765xi` |
| `nrf52`     | `src/platform/nrf52/nrf52.nfchip`           | `nrf52840` |
| `rp2350`    | `src/platform/rp2350/rp2350.nfchip`         | `rp2350a_4m`, `rp2354b` |
| `native`    | `src/platform/native/native.nfchip`         | `native` (targets `native` and `test`) |

The STM32F7 description covers the lines F72x (`stm32f722xe`), F74x
(`stm32f745xg`, `stm32f746xg`) and F76x (`stm32f765xi`). An instance that
differs between the lines has variants named by the lines that share them:
`f72x`, `f74x`, `f76x`, and `f72x_f74x` where F72x and F74x agree and F76x
differs (`uart4` has three, `uart1` two). A chip has the U(S)ARTs, SPIs and
timer channels of its line, gpio on every port of its largest package, and
`usb_vcp` and `usb_vcp2`. TIM6 and TIM7, the basic timers, have no instances: they have no
channels or pins, and TIM7 is the system time.

The STM32F4 description covers the lines F405 (`stm32f405xg`), F411
(`stm32f411xe`) and F446 (`stm32f446xe`), with variants named the same way:
`f405`, `f411`, `f446`, and `f405_f411`, `f405_f446`, `f411_f446` where two
lines agree. A chip has the U(S)ARTs, SPIs and timer channels of its line,
gpio on every port of its packages, and `usb_vcp` and `usb_vcp2`. The F405 has PI0 and PI1 in
the WLCSP90 package only. TIM6 and TIM7 of the F405 and F446 have no instances, and TIM7
is their system time. The F411 has no basic timers: its system time runs on
TIM11, which has no instance on the F411 (`stm32f4xx/systime.h`). The F405
declares its CCM RAM as `ram ram_ccm`, after `ram`; only the CPU reaches it,
not the DMA, and nothing is placed there.

The nRF52 description covers the `nrf52840`. It has the pins P0.00 to P1.15 and
no `dma` kind: each peripheral has its own EasyDMA. A chip has `gpio` on every
pin, `uart0`, `uart1`, `spi0` to `spi2`, the 16 channels `pwm0_ch0` to
`pwm3_ch3`, `usb_vcp` and `usb_vcp2`. `pin_tx` of `uart`, `pin_rx` of `uart0`
and `pin` of `pwm` offer the 27 pins without the note "low frequency I/O" in the
product specification, which limits a signal to 10 kHz. The pins of `spi` are
these and P1.13 to P1.15. `pin_rx` of `uart1` offers `pin_none` only. The timers
have no instances; TIMER4 is the system time. `/int` is the last 128K of the flash.

The RP2350 description covers `rp2354b`, the RP2350 with 48 GPIO and 2 MB of
flash in the package, and `rp2350a_4m`, the RP2350 with 30 GPIO and the 4 MB of
external flash of the Raspberry Pi Pico 2. The pins have no ports (`pin_00` ..
`pin_47`); `rp2350a_4m` has the first 30 (`with pin "" members=30`). Each of
the 16 DMA channels (`dma_00` .. `dma_15`, `channels=64`) takes any transfer
request, so the `channel` of a DMA option is the transfer request number. The
flash has sectors of 4K, and `l1conf="128K"` sets the size of `/int`. A chip
has `uart0`, `uart1`, `spi0`, `spi1`, the PWM channels `pwm0_a` ..
`pwm11_b`, of which `rp2350a_4m` has those up to `pwm7_b`, gpio on every pin,
and `usb_vcp` and `usb_vcp2`. Both chips build and have not run on hardware.

## File layout

A description file is UTF-8 text in the KDL subset of
[Module description format](module_description_format.md#kdl-subset). The
first node names the format and its version, then one `family` node and its
`chip` nodes follow.

```kdl
// Hardware description of the STM32F7 family, see docs/hardware_descriptions.md
nodeflight-hardware version=1

family stm32f7xx memory=flash {
    // Resources pin_a00 .. pin_k15 (ports A to K, pins 0 to 15), and pin_none
    pin name="pin_{unit}{member:02}" {
        units "a" "b" "c" "d" "e" "f" "g" "h" "i" "j" "k" members=16
    }
    // Resources dma_1_0 .. dma_2_7 (DMA1 and DMA2, streams 0 to 7), and dma_none
    dma name="dma_{unit}_{member}" {
        units "1" "2" members=8
    }

    // One gpio instance per pin of the ports that a chip selects with `with gpio`: gpio_a00 on pin_a00, ...
    gpio

    uart uart1 USART1 0 {
        pin_tx pin_none
        pin_rx pin_none
        dma_tx dma_none
        dma_rx dma_none
        pin_tx pin_a09 af=7
        pin_rx pin_a10 af=7
        dma_tx dma_2_7 channel=4
        dma_rx dma_2_2 channel=4
    }
    timer tim1_ch1 1 1 TIM1_UP_TIM10_IRQn {
        pin pin_none
        pin pin_a07 af=1 complementary=#true
        pin pin_a08 af=1
        dma dma_2_6 channel=0
        dma dma_none
    }
    usb_vcp usb_vcp 0
    usb_vcp usb_vcp2 1
}

chip stm32f722xe family=stm32f7xx {
    with pin a b c d e f g h i
    with dma 1 2
    with gpio a b c d e f g h i
    with uart uart1
    with timer tim1_ch1
    with usb_vcp usb_vcp usb_vcp2

    flash origin=0x08000000 size="512K" sectors="16K*4 64K 128K*3"
    ram ram origin=0x20000000 size="256K"
}
```

The family node holds every instance of every chip of the family. A chip
lists what it has with `with` nodes; a unit (port, DMA controller) or
instance that the chip does not list is not in its tables, and a chip can
have only the first members of a unit (see [Chips](#chips)). The `flash` and `ram` nodes give
the memory of the chip.

## Nodes

| Node                   | Arguments                    | Properties                          | Children        |
| ---------------------- | ---------------------------- | ----------------------------------- | --------------- |
| `nodeflight-hardware`  | none                         | `version=1`                         | none            |
| `family`               | name                         | `memory`                            | below           |
| `chip`                 | name                         | `family`                            | `with`s, `flash`, `ram` |

Children of `family`, the resource kinds first:

| Node                    | Arguments                    | Properties                          | Children        |
| ----------------------- | ---------------------------- | ----------------------------------- | --------------- |
| `pin`                   | none                         | `name`                              | `units`s        |
| `dma`                   | none                         | `name`, `channels`                  | `units`s        |
| `<type>` (pin group)    | none                         | none                                | none            |
| `<type>` (instance)     | tag, then storage arguments  | `variant`                           | options         |

Children of `pin` and `dma`:

| Node                    | Arguments                    | Properties                          | Children        |
| ----------------------- | ---------------------------- | ----------------------------------- | --------------- |
| `units`                 | unit names                   | `members`                           | none            |

An option is a node named by an argument of the peripheral type:

| Node                    | Arguments   | Properties                                    |
| ----------------------- | ----------- | --------------------------------------------- |
| `<arg>`, kind `pin`     | resource    | `af`, `complementary`; none for `pin_none`    |
| `<arg>`, kind `dma`     | resource    | `channel`; none for `dma_none`                |

Children of `chip`:

| Node                    | Arguments                    | Properties                  |
| ----------------------- | ---------------------------- | --------------------------- |
| `with pin`              | units                        | `members`                   |
| `with dma`              | units                        | `members`                   |
| `with <type>`, pin group | units of `pin`              | none                        |
| `with <type>`           | tags                         | `<tag>=<variant>`           |
| `flash`                 | none                         | `origin`, `size`, `sectors`, `l1conf` |
| `ram`                   | name                         | `origin`, `size`            |

### Resources

- A resource kind, `pin` or `dma`, lists its units, the ports of the pins
  or the DMA controllers, in `units` nodes: the names of the units, and
  `members`, the resources of each unit of the node (16 pins of a port, 8
  streams of a controller). A kind has several `units` nodes where its
  units differ in size:
  ```kdl
  pin name="pin_{unit}_{member:02}" {     // nRF52840: pin_0_00 .. pin_0_31, pin_1_00 .. pin_1_15
      units "0" members=32
      units "1" members=16
  }
  pin name="pin_{member:02}" {            // RP2040: pin_00 .. pin_29, one unit
      units "" members=30
  }
  ```
  A unit name is one letter `a`-`z` or digit, unique in the kind; a digit
  can be written as a number (`units 1 2`, `with dma 1 2`). `""` names the
  single unit of a kind whose names have no unit.
- `channels` of `dma`, optional, is the number of request channels of the
  DMA controllers, 1 to 256, 16 without it. It bounds the `channel` of a DMA
  option.
- `name` is the template of the resource names: `<kind>_{unit}<sep>{member}`
  or `<kind>_{member}`. `<sep>` is one ASCII punctuation character other
  than a brace, a quote or a backslash, or none. `{member}` writes the member in decimal,
  `{member:0N}` in at least N digits with leading zeros (N 1 to 9).
  `pin_{unit}{member:02}` gives `pin_a00` .. `pin_a15`,
  `dma_{unit}_{member}` gives `dma_1_0` .. `dma_1_7`. Each kind also has
  `<kind>_none`.
- The generator numbers the resources of a kind, `rs_id_t.num`: a unit's
  first number is the sum of the members of the units before it in the
  kind, the number of a resource that plus its member. A pin of the STM32
  is `port * 16 + pin` (`pin_a00` 0, `pin_b03` 19), a DMA stream
  `(controller - 1) * 8 + stream` (`dma_2_4` 12); `pin_1_00` of the
  nRF52840 above is 32. The number of a resource stays the same on every
  chip of the family, whatever units or members the chip leaves out. `pin_none` and
  `dma_none` are `RS_NUM_NONE`, 0xffff; the numbers of the others are
  below it, so the members of a kind add up to at most 65534.
- The drivers do not decode the number. `rs_get_place()` gives a driver the
  unit, its position in the kind (port `a` 0, DMA controller `1` 0), and
  the member in the unit, from the unit table of the kind (see
  [Resource table](#resource-table)); the driver maps them to its hardware.
- `pin_none` and `dma_none` mean "no resource" to the drivers. Any number of
  slots take them (`RS_COUNT_INF`); every other resource is taken once.
- `pin` and `dma` are each at most once, before the instances. A family
  without them has no resources. `native.nfchip` has the pins `pin_a00` .. `pin_a15`, which only the unit tests claim.

### Instances

- An instance node is named by its peripheral type (`uart`), the `name` of
  a `peripheral` node of the peripheral type descriptions of the target.
  The first argument is the tag that `per` lines use (`uart1`). Tags are
  C identifiers, unique in the family.
- The further arguments, C identifiers or integers, are the arguments of
  the macro `<TYPE>_DEF` of the driver header (`UART_DEF(USART1, 0)`), which
  builds the constant definition of the instance: register block, IRQ,
  index. An instance without them has `NULL` as storage.
- Each child is an option: a resource that the argument of its name accepts.
  The resource is of the kind of the argument (`kind` in the peripheral type
  description) and of the family. Every argument has at least one option.
  The options keep their order; the CAP class lists them in it.
- The attribute of an option is the value the driver reads from
  `pp_inst_rs_t.attr`:
  - a pin: `af`, the alternate function, 0 to 15; without `af` the attribute
    is 0, a pin that the driver uses as GPIO. `complementary=#true` adds
    `0x0100`: the pin is the complementary output CHxN of a timer channel.
  - a DMA stream: `channel`, the request channel of the stream, 0 to
    `channels` - 1 of the `dma` node: 0 to 15 by default.
  - `pin_none`, `dma_none`: 0, no properties.
- An option repeated with another attribute is an error, as the firmware
  takes the first. A repeat with the same attribute is accepted and kept.
- A pin group, `<type>` without a tag or properties, declares one instance
  per pin that a chip has of the units of `pin` it selects with `with <type>`:
  `gpio_a00` on `pin_a00`, attribute 0, no storage. The tag is the name of
  the pin with the type for its prefix (`gpio_0_31` on `pin_0_31`). The
  type has exactly one argument, of kind `pin`. A type has either one pin
  group or tagged instances.

### Variants

An instance that differs between chips of the family (other pins, another
DMA map) is declared once per variant, each declaration complete:

```kdl
family stm32f7xx {
    ...
    uart uart4 UART4 3 variant=a {
        pin_tx pin_a00 af=8
        pin_tx pin_h13 af=8
        ...
    }
    uart uart4 UART4 3 variant=b {
        pin_tx pin_a00 af=8
        ...
    }
}

chip stm32f722xe family=stm32f7xx {
    with uart uart1 uart2 uart4=a
}
```

- `variant` is a C identifier, unique among the declarations of the tag.
  Either every declaration of a tag has a `variant`, or the tag has one
  declaration without.
- A chip that has an instance with variants picks one, `<tag>=<variant>`.
  There is no default variant and no merging of declarations.
- The tag stays the same in the tables (`uart4`): a `per` line does not
  depend on the variant.

### Chips

- `chip` takes the name of the chip, the `variant` of its targets
  (`builddef/targets.pbb`), and `family`, the name of the family node of
  the file. Chip names are unique in the file.
- `with pin` lists the ports of the chip, `with dma` its DMA controllers,
  by the unit names of the kind. `pin_none` and `dma_none` come with the
  kind. The property `members` limits the units of the node, see
  [Limited units](#limited-units).
- `with <type>` lists the instances of the chip by tag, and picks the
  variant of an instance with variants as a property. For a type with a pin
  group, it lists the units of `pin` whose pins get an instance; each is a
  unit of the chip.
- A type can have several `with` nodes, to keep lines short. An entry
  given twice is an error.
- Every option of every instance of the chip names a resource on a unit of
  the chip: an instance with an option on a unit that the chip lacks is
  an error. Select another variant, or declare one. An option on a member
  beyond `members` of its unit is left out.
- `flash` and `ram` give the memory of the chip, see [Memory](#memory).

### Limited units

A chip that has only the first members of a unit gives their number with
`members` of `with pin` or `with dma`:

```kdl
family fam memory=host {
    pin name="pin_{unit}{member:02}" {
        units "a" "b" members=16
    }
    gpio
    uart uart1 USART1 0 {
        pin_tx pin_a02 af=7
        pin_tx pin_a09 af=7
        pin_rx pin_none
        pin_rx pin_a10 af=7
    }
}

chip small family=fam {
    with pin a members=8        // pin_a00 .. pin_a07
    with pin b                  // pin_b00 .. pin_b15
    with gpio a b               // gpio_a00 .. gpio_a07, gpio_b00 .. gpio_b15
    with uart uart1             // pin_tx: pin_a02; pin_rx: pin_none
}
```

- `members=<n>` gives the chip members 0 to n - 1 of each unit that the node
  names. Without it, the chip has all members of the units. `with` nodes of
  the same kind can give different limits to different units.
- n is an integer from 1 to `members` of the unit in the family, the
  smallest of them for a node with several units. A node with `members`
  names at least one unit.
- The numbers of the resources and the bits of the claims are those of the
  family: `pin_b00` is 16 on `small`. `members` in the
  [unit table](#resource-table) of the chip is n.
- A pin group has an instance per pin of the chip. `with <type>` of a pin
  group takes no `members`; the limit of the unit in `with pin` applies.
- An option on a member that the chip lacks because of the limit is left
  out of the instance on that chip. An option on a unit that the chip does
  not list stays an error, as does an option on a resource that the family
  lacks.
- Every argument of an instance of the chip keeps at least one option.
  `pin_none` and `dma_none` count where the description lists them for the
  argument.

```
[hwdesc error]: t.nfchip:33: Invalid members 17, expected 1 to 16
[hwdesc error]: t.nfchip:18: Missing option of arg pin_tx in uart1 on chip big: every pin beyond members
```

The second error has the line of the instance.

### Memory

`memory` of the family node says where the images of its chips run:

- `memory=flash`: from the flash of the chip. Each chip node has one `flash`
  node and `ram` nodes, from which the build generates `memory.ld`, the
  `MEMORY` block of the link. `stm32f7xx.nfchip`, `nrf52.nfchip`.
- `memory=host`: as a process of the build machine, placed by the default
  linker script of the host. The chip nodes have no `flash` or `ram` nodes.
  `native.nfchip`.

```kdl
chip stm32f746xg family=stm32f7xx {
    ...
    // RM0385 rev 9, page 79, table 3: sectors 0-3 32K, 4 128K, 5-7 256K
    flash origin=0x08000000 size="1M" sectors="32K*4 128K 256K*3"
    // DTCM, SRAM1 and SRAM2 (RM0385 rev 9, page 74, 2.3)
    ram ram_tcm origin=0x20000000 size="64K"
    ram ram origin=0x20010000 size="240K"
    ram ram2 origin=0x2004c000 size="16K"
}
```

- `origin` is the address of the region, a hexadecimal integer.
- A size is a string `<n>`, `<n>K` or `<n>M`: bytes, KiB or MiB, as in a
  linker script. KDL has no bare word that starts with a digit, so the
  quotes are needed.
- `sectors` lists the sector sizes of the flash in address order, from the
  flash chapter of the reference manual; `<size>*<count>` repeats a size.
  `size` is the size of the flash in the datasheet; the sectors add up to it.
- The flash makes two regions: `FLASH_APP` holds the program;
  `FLASH_L1CONF`, the sectors at the end of the flash, holds the internal
  disk `/int` (the symbols `__l1conf_start` and `__l1conf_end` of
  `cortex_m.ld` and `RP2350.ld`). The region of `/int` belongs to the chip, not
  to the deployment, so the build links without one.
- `l1conf`, optional, is the size of `/int`, for a flash whose last sector
  is too small for the disk: `l1conf="128K"` takes the last 32 sectors of
  `sectors="4K*512"`. The size is the total of whole sectors at the end of
  the flash, and leaves at least one sector for the program. Without
  `l1conf`, `/int` is the last sector.
- A `ram` node makes the region of its name in capitals: `ram` is `RAM`,
  `ram_tcm` is `RAM_TCM`, `ram2` is `RAM2`. The names are lowercase C
  identifiers. `ram` is required: `cortex_m.ld` and `RP2350.ld` place data, bss,
  heap and the stack in `RAM`. The other regions are declared for code that
  places sections there; today none does.

| Node             | Region          | Attributes | Origin                 | Length                 |
| ---------------- | --------------- | ---------- | ---------------------- | ---------------------- |
| `ram <name>`     | `<NAME>`        | `xrw`      | `origin`               | `size`                 |
| `flash`          | `FLASH_APP`     | `rx`       | `origin`               | the sectors before `FLASH_L1CONF` |
| `flash`          | `FLASH_L1CONF`  | `rx`       | after `FLASH_APP`      | `l1conf`, or the last sector |

The `ram` regions come first, in the order of the description, then the
flash regions: the order of the hand-written scripts that `memory.ld`
replaced, which matters to lld for sections that no script places.

## Generated files

The language `hwdesc` (`builddef/lib/hwdesc/`) reads the description of the
target's family and the peripheral type descriptions of the target, and
writes four files to `build/<target>/.../hwdesc/`, and a fifth for a target
that links with a memory map:

- `resource_index.c`: `const rs_kind_decl_t resource_index_kinds[]`, the
  kinds of resources of the chip sorted by prefix, each with the table of
  its units on the chip, and `resource_index_kind_count`; see
  [Resource table](#resource-table).
- `peripheral_index.c`: `const pp_inst_decl_t peripheral_index[]` with the
  option lists `peripheral_index_<tag>_rscs` and their lengths
  `num_rscs_opts`, and `peripheral_index_count`. An instance of a type
  without arguments has no list, `rscs` is `NULL`.
  The instances are sorted by the name of their type, then in the order of
  the description; a pin group at its position, unit by unit. It includes
  the driver header `<file>.h` of each peripheral type that has instances.
- `resource_index.h`, `peripheral_index.h`: the declarations of the arrays
  and counts. `resource_index.h` also defines `RESOURCE_INDEX_BITS`, the
  bits of the claims, and `peripheral_index.h` the unit slots of each
  numbered peripheral type, see [Unit slots](#unit-slots). The rest does
  not depend on the chip.
- `memory.ld`: the `MEMORY` block of the chip, see [Memory](#memory).

```c
/* peripheral_index.c, generated, trimmed */
static const pp_inst_rs_t peripheral_index_uart1_rscs[] = {
    { .attr = 0, .num = RS_NUM_NONE, .kind = RS_TYPE_PIN, .arg_nr = UART_ARG_PIN_TX }, /* pin_none */
    ...
    { .attr = 7, .num = 9, .kind = RS_TYPE_PIN, .arg_nr = UART_ARG_PIN_TX }, /* pin_a09 */
    ...
    { .attr = 4, .num = 15, .kind = RS_TYPE_DMA, .arg_nr = UART_ARG_DMA_TX }, /* dma_2_7 */
    ...
};

const pp_inst_decl_t peripheral_index[] = {
    { .decl = &gpio_md_gpio, .tag = "gpio_a00", .rscs = peripheral_index_gpio_a00_rscs, .storage = NULL, .num_rscs_opts = 1 },
    ...
    { .decl = &uart_md_uart, .tag = "uart1", .rscs = peripheral_index_uart1_rscs, .storage = UART_DEF(USART1, 0), .num_rscs_opts = 11 },
    ...
    { .decl = &usb_vcp_md_usb_vcp, .tag = "usb_vcp", .rscs = NULL, .storage = USB_VCP_DEF(0), .num_rscs_opts = 0 },
    { .decl = &usb_vcp_md_usb_vcp, .tag = "usb_vcp2", .rscs = NULL, .storage = USB_VCP_DEF(1), .num_rscs_opts = 0 },
};

const int peripheral_index_count = 191;
```

An option, `pp_inst_rs_t` of 6 B, holds the `num` and `kind` of the
`rs_id_t` of its resource side by side, which `pp_get_rs_id()` joins; the
comment gives the name.

### Resource table

`resource_index_kinds[]` has one `rs_kind_decl_t` (`src/core/resource.h`)
per kind of the chip, with the descriptor of the names of its resources and
its units on the chip, `rs_unit_decl_t`, in the order of the family:

| Field           | `pin` of the STM32 | `dma` of the STM32    |
| --------------- | ------------------ | --------------------- |
| `prefix`        | `"pin"`            | `"dma"`               |
| `kind`          | `RS_TYPE_PIN`      | `RS_TYPE_DMA`         |
| `member_sep`    | 0, none            | `'_'`                 |
| `member_digits` | 2, of `{member:02}` | 1, of `{member}`     |
| `unit_count`, `units` | the ports of `with pin` | the controllers of `with dma` |
| `bit_base`      | after the kinds before it | after the kinds before it |

| Field of a unit | Value                                                   |
| --------------- | ------------------------------------------------------- |
| `num_base`      | the number of member 0: the members of the units before it in the family |
| `members`       | its resources on the chip: `members` of its `with` node, or else of its `units` node |
| `index`         | its position in the family: port `a` 0, controller `1` 0 |
| `name`          | its character, 0 for the unit `""`                      |

Resource `num` of a kind is member `num - num_base` of the unit that holds
it, as `rs_get_place()` gives it. `rs_get_name()` writes the prefix, `_`,
the name of the unit unless 0, `member_sep` unless 0, and the member in
decimal, in at least `member_digits` digits: 19 of `pin` is `pin_b03`, 12
of `dma` is `dma_2_4`; `RS_NUM_NONE` is `<prefix>_none`.

```c
/* resource_index.c of stm32f722xe, generated, trimmed */
static const rs_unit_decl_t resource_index_dma_units[] = {
    { .num_base = 0, .members = 8, .index = 0, .name = '1' },
    { .num_base = 8, .members = 8, .index = 1, .name = '2' },
};

static const rs_unit_decl_t resource_index_pin_units[] = {
    { .num_base = 0, .members = 16, .index = 0, .name = 'a' },
    ...
    { .num_base = 128, .members = 16, .index = 8, .name = 'i' },
};

const rs_kind_decl_t resource_index_kinds[] = {
    /* dma_1_0 .. dma_2_7, dma_none: 17 resources */
    { .prefix = "dma", .kind = RS_TYPE_DMA, .member_sep = '_', .member_digits = 1, .unit_count = 2, .units = resource_index_dma_units, .bit_base = 0 },
    /* pin_a00 .. pin_i15, pin_none: 145 resources */
    { .prefix = "pin", .kind = RS_TYPE_PIN, .member_sep = 0, .member_digits = 2, .unit_count = 9, .units = resource_index_pin_units, .bit_base = 16 },
};

const int resource_index_kind_count = 2;

/* resource_index.h of stm32f722xe, generated, trimmed */
#define RESOURCE_INDEX_BITS 192
```

The NFCP capability class numbers the resources kind by kind in the order
of the table (`rs_get_by_index()`); within a kind the members of the units
of the chip, in the order of the family, then `<prefix>_none`. The order is
that of the names on the STM32, as `none` sorts after every port letter
`a` to `k` and every controller digit; the generator checks it for every
chip, and rejects a description whose names sort otherwise (units listed
out of the order of their names, a `{member}` without leading zeros past
9).

`rs_allocate()` keeps one bit per resource, at `bit_base + num`, in a
static bitmap of `RESOURCE_INDEX_BITS` bits: the members of all units of
the family of each kind, 24 bytes on the STM32F7. `pin_none` and
`dma_none` have no bit.

### Unit slots

A driver that keeps a table per hardware unit (`uart_ifs[]` of `uart.c`,
indexed by the UART, `timers[]` of `timer.c`, indexed by the timer) sizes it
with a macro of `peripheral_index.h`:

```c
/* peripheral_index.h of every chip of stm32f7xx, generated, trimmed */
#define PERIPHERAL_INDEX_SPI_UNITS 6
#define PERIPHERAL_INDEX_TIMER_UNITS 14
#define PERIPHERAL_INDEX_UART_UNITS 8
```

The chips of `stm32f4xx` get 5 SPI, 14 timer and 6 UART slots.

The `unit` node of the peripheral type description
([Peripheral type descriptions](peripheral_descriptions.md#nodes)) names the
storage argument that holds the unit and the first unit:
`unit storage=2 first=0` of `uart` takes `0` of `uart uart1 USART1 0`, and
`unit storage=1 first=1` of `timer` takes `4` of `timer tim4_ch2 4 2 ...`.
`PERIPHERAL_INDEX_<TYPE>_UNITS` is the highest unit of the type over every
declaration of the family, variants and instances of other chips included,
minus `first`, plus one; 0 without declarations. Every chip of a family gets
the same value, so the drivers have one layout in the family. A type without
`unit` gets no macro. A declaration whose storage argument is missing, not an
integer or below `first` fails:

```
[hwdesc error]: src/platform/stm32f7xx/stm32f7xx.nfchip:26: Missing unit of uart1, expected integer >= 0 as storage argument 2
[hwdesc error]: src/platform/stm32f7xx/stm32f7xx.nfchip:44: Invalid unit 'ID' of uart1, expected integer >= 0 as storage argument 2
```

`src/core/peripheral.c` and `src/core/resource.c` read the tables. The NFCP
capability class numbers the instances by their position, and the resources
as in [Resource table](#resource-table). The order of the instances is that
of the linker sections that held them before the tables were generated.

```
/* memory.ld of stm32f722xe, generated, without its comments */
MEMORY
{
RAM (xrw)         : ORIGIN = 0x20000000, LENGTH = 256K
FLASH_APP (rx)    : ORIGIN = 0x08000000, LENGTH = 384K
FLASH_L1CONF (rx) : ORIGIN = 0x08060000, LENGTH = 128K
}
```

The link reads `memory.ld` and then the linker script of the architecture,
`src/platform/cortex_m/linker/cortex_m.ld`, which places the sections into the
regions: `-Wl,-T,<objdir>/hwdesc/memory.ld -Wl,-T,src/platform/cortex_m/linker/cortex_m.ld`.
The RP2350 targets use `src/platform/rp2350/linker/RP2350.ld`.

## Build

The generator checks the whole file, every chip, before it writes anything,
and fails the build with messages of the form

```
[hwdesc error]: src/platform/stm32f7xx/stm32f7xx.nfchip:20: Invalid resource dma_1_0 for pin_tx, expected kind pin
[hwdesc error]: src/platform/stm32f7xx/stm32f7xx.nfchip:21: Unknown resource pin_j06 of uart1 on chip stm32f722xe
[hwdesc error]: src/platform/stm32f7xx/stm32f7xx.nfchip:505: Unknown instance uart9 of uart in family stm32f7xx
[hwdesc error]: src/platform/stm32f7xx/stm32f7xx.nfchip:541: Missing variant of uart5, expected uart5=<one of a, b>
[hwdesc error]: src/platform/stm32f7xx/stm32f7xx.nfchip:525: Invalid sectors, total 384K, expected size 512K
[hwdesc error]: src/platform/stm32f7xx/stm32f7xx.nfchip:556: Overlapping regions RAM 0x20010000-0x2004c000 and RAM2 0x2004b000-0x2004f000
```

Checked: the format and version; each kind once, before the instances;
peripheral types and argument names against the peripheral type
descriptions; the kind of each option's resource against the kind of its
argument; resources that exist in the family and on a unit of the chip; at least one
option per argument, in the family and on the chip, at most 255 per instance
(`num_rscs_opts`); `members` of `with pin` and `with dma`, on these nodes only; tags unique across types, pin groups included;
duplicate variants, chips, `with` entries and units; variants picked where
needed and only there; `with` entries that exist in the family; resource
names of at most 15 characters (`RS_NAME_LEN`); the order of the
resources of the kind table equal to that of their names, and at most 65536
bits of claims; `memory` of the family;
memory nodes in the chips of a `memory=flash` family only, there one `flash`
and a `ram ram`; sizes and sector lists that parse, sectors that add up to
the size of the flash and number at least two; the `name` template of each
kind and its unit names, fewer than 65535 members per kind; region names unique; regions
within the 32-bit address space and without overlaps, flash and RAM
together; a target that links with `memory.ld` on a family with
`memory=host`; the unit of every declaration of a numbered peripheral type.

A storage argument that the driver macro does not take, or a register name
the chip lacks, fails the compile of `peripheral_index.c`.

The generated files are written only when their content changes, and the
rule has `restat`: a comment in the description recompiles and relinks
nothing. The Arm targets link with `link_depfile` (`builddef/targets.pbb`):
the linker lists the scripts it read, and ninja links again when `memory.ld`
changes. The link of lead-lib takes no other dependencies;
`peripheral_index.o`, one of the objects of the link, comes from the same
build as `memory.ld`, so a clean build has `memory.ld` before the link. Every
compile depends on `hwdesc/headers.stamp`, which is built after the two
headers, as for the module descriptions
([Module description format](module_description_format.md#build)).

### Registration

The `.pbb` of the family registers its description with `lib.lang.hwdesc.mod`.
The platform module gates the family by the target's variant, so the
description of the family is that of the target:

```
lib.merge [
    (lib.lang.c.mod { src = ["${cwd}/platform.c", "${cwd}/systime.c",]; ... }),
    (lib.lang.hwdesc.mod { src = "${cwd}/stm32f7xx.nfchip"; }),
]
```

The chip is the target's `config.variant`; `chip = "<name>"` overrides it,
as `native.pbb` does for the targets `native` and `test`. A target has one
family description. The peripheral types are those that the drivers register
in `peripherals` of `lib.lang.moddesc.mod`.

The `.pbb` of the architecture links with the memory map through
`lib.lang.hwdesc.link`, which names its linker script; `cortex_m.pbb`, for the
architectures `stm32` and `nrf52` (`rp2350.pbb` names `linker/RP2350.ld`):

```
(lib.gate (|self| self.config.arch == "stm32" || self.config.arch == "nrf52")
    (lib.lang.hwdesc.link { script = "${cwd}/linker/cortex_m.ld"; })),
```

The target then gets `memory.ld`, and the link reads it and the script. A
target without `lib.lang.hwdesc.link`, as `native` with its own `native.ld`,
gets no `memory.ld`.

The tests of the generator, which cover variants and memory maps:

```
python3 builddef/lib/hwdesc/hwdesc_tests.py
```

## Adding a chip

1. Add a target for it to `builddef/targets.pbb`; its name is the chip
   name. The default build builds every target there but `test`. For an
   STM32, add its startup file and the define of its device header to
   `vendor/stm32/stm32.pbb`. For an nRF52, add its `system_<chip>.c` and
   define to `vendor/nrf/nrfx.pbb`.
2. Add `chip <name> family=<family>` to the description of the family, with
   `with` nodes for its ports, DMA controllers and instances, from its
   datasheet. Give `members` for a unit of which the chip has only the first
   members.
3. Where an instance of the new chip differs from the declaration in the
   family, give the family a variant of it, and pick a variant in every chip
   that has the instance. The other chips pick the declaration they had, now
   a variant, so their tables stay the same.
4. Add its `flash` and `ram` nodes, from the flash chapter of its reference
   manual and its datasheet; note the document, revision and page in a
   comment.
5. Run `./build.sh`.
6. For an STM32, run the check against stm32-data, see
   [Checking against stm32-data](#checking-against-stm32-data), and resolve
   each difference from the datasheet or the reference manual.

## Checking against stm32-data

`tools/hwdesc_check.py` compares the chip nodes of the STM32 family
descriptions with the chip data of embassy's
[stm32-data-generated](https://github.com/embassy-rs/stm32-data-generated)
(`data/chips/<part>.json`). The data is not ST's own and changes often, so
the check runs by hand: it is no part of the build or of the test suite, and
it never writes a description. The descriptions, from ST's datasheets and
reference manuals, stay the reference; a difference is resolved from those
documents, not by copying the data.

```
python3 -I tools/hwdesc_check.py [--data <dir>] [--chip <name>]... [<family.nfchip>...]
```

- Without arguments it checks every chip of `src/platform/stm32*/*.nfchip`.
  `--chip` limits the check to the named chips.
- Without `--data` it makes a shallow, sparse checkout of the data into
  `~/.cache/nodeflight/stm32-data-generated`, with only the part files of the
  checked chips, and updates it to the latest commit on each run (git and
  network needed). `--data <dir>` uses an existing checkout instead and
  fetches nothing.
- Exit status: 0 without differences, 1 with differences, 2 on a usage,
  data or fetch error (`[check error]: ...` on stderr).

### Parts

A chip name stands for the parts of every package: `stm32f722xe` is
`STM32F722?E.json` (`STM32F722IE`, `RE`, `VE`, `ZE`). The check takes the
union over the parts: a port, pin or alternate function that any package has
is in the data. The heading of each chip lists the parts.

### Compared

| What | Description | Data |
| - | - | - |
| Ports | `with pin` | the ports of the pins of the parts |
| DMA streams | `with dma` | `DMA<c>_CH<s>` of `cores[0].dma_channels` |
| gpio | `with gpio` ports | the ports of the pins of the parts |
| Instances | the instances of the chip, variant picked | peripherals mapped by `TYPE_MAP` |
| Options | each option of an instance | pins (`pin`, `signal`, `af`) and `dma_channels` (`signal`, `channel`, `request`) of the peripheral |
| Memory | `flash` origin and `sectors`, `ram` | flash banks `BANK_*` split by `erase_size`, `ram` regions |

`TYPE_MAP` in the script maps each peripheral type to the data, one entry
per type, each argument to the signals it takes:

| Type | Tag | Data peripheral | Arguments |
| - | - | - | - |
| `uart` | `uart{n}` | `USART{n}`, `UART{n}` | `pin_tx`, `dma_tx`: `TX`; `pin_rx`, `dma_rx`: `RX` |
| `spi` | `spi{n}` | `SPI{n}` | `pin_sck`: `SCK`; `pin_mosi`: `MOSI`; `pin_miso`: `MISO`; `dma_tx`: `TX`; `dma_rx`: `RX` |
| `timer` | `tim{n}_ch{c}` | `TIM{n}` | `pin`: `CH{c}`, and `CH{c}N` as `complementary=#true`; `dma`: `CH{c}` |
| `usb_vcp` | `usb_vcp` | `USB_OTG_FS` | none |

`usb_vcp2`, the second CDC interface of `usb_vcp`, has no data peripheral and is not compared.

A field of the tag that the peripheral name does not hold, `{c}` of a timer,
takes each value that a signal of the peripheral gives: `TIM3` with `CH1` to
`CH4` makes `tim3_ch1` to `tim3_ch4`. A pin option is the pin, `af` and
`complementary`; a DMA option the stream and `channel` (`request` of the
data; `DMA2_CH3` is `dma_2_3`). A new peripheral type needs an entry: the
script stops with an error for a type of a description without one, and for
an argument of a type that the entry lacks.

The data can list one stream of an argument with several request channels
(DMA2 stream 6 takes TIM1_CH3 on channel 0 and on channel 6). The
description holds one channel per stream, and matches when it is one of
them. The same holds for a pin with several alternate functions.

Memory compares address ranges, not names: the RAM regions of each side are
merged where adjacent (`ram_tcm` and `ram` of the F746 are the data's `DTCM`
and `SRAM`). A chip with several layouts in the data (the single- and
dual-bank flash of the F76x) matches when the description equals one; a
mismatch is listed against the first.

### Known data errors

`KNOWN_DATA_ERRORS` in the script lists differences that errors of the data
cause, each confirmed against ST's documents: the chips, the instance, the
difference line as the report writes it, and the reason with the document and
page. The report keeps such a line as information, so a correct description
checks clean:

```
  spi2 SPI2
    ~ + dma_tx dma_1_6 channel=9: known data error, F74x has DMA channels 0-7 only, RM0385 rev 9 pages 230, 251
```

A listed error that the data no longer has is reported as information too
(`~ spi2: known data error not in data: + dma_tx dma_1_6 channel=9`); the
entry can then leave the list.

| Chips | Instance | Line | Reason |
| - | - | - | - |
| `stm32f745xg`, `stm32f746xg` | `spi2` | `+ dma_tx dma_1_6 channel=9`, `+ dma_rx dma_1_1 channel=9` | The F74x selects channels 0 to 7, `CHSEL[2:0]` (RM0385 rev 9, 8.5.5, page 251), and its request map has no channel 9 (tables 25-26, pages 230-231). The data has the channel 9 requests of the F76x map (RM0410 rev 5, table 27, page 252). |
| `stm32f745xg`, `stm32f746xg` | `spi4` | `+ dma_tx dma_2_2 channel=9` | As above, RM0410 rev 5, table 28, page 253. |

### Ignored

- `pin_none` and `dma_none`: NodeFlight's own.
- Data peripherals outside `TYPE_MAP` (I2C, ADC, `USB_OTG_HS`, ...): listed
  in one `ignored:` line per chip.
- Data peripherals of a mapped type without the signals of an instance,
  TIM6 and TIM7 (basic timers without channels): listed in one
  `no instances:` line.
- Signals that no argument takes (`CTS`, `NSS`, `BKIN`, timer DMA on `UP`
  or `TRIG`), and pins without `af` (`VBUS`).
- The pins of a port: the check compares ports, whatever their `members`; a
  port with fewer than 16 pins in the data gets an information line.

### Output

One heading per chip with its parts, then one line per difference, grouped
under the instance (with its data peripheral), `ports`, `dma`, `gpio` or
`memory`; a last line counts the differences. The options are written as in
the description, so a line can be copied into it.

| Marker | Meaning |
| - | - |
| `-` | in the description, not in the data |
| `+` | in the data, not in the description |
| `~` | information, not counted as a difference |

The check of the `stm32f746xg` node before its fixes (commit ee06921), abridged:

```
data stm32-data-generated 51b3a9b (/home/user/.cache/nodeflight/stm32-data-generated)
chip stm32f746xg (src/platform/stm32f7xx/stm32f7xx.nfchip): STM32F746BG STM32F746IG STM32F746NG STM32F746VG STM32F746ZG
  ports
    ~ port k: pins 00-07 only
  gpio
    + port j
    + port k
  uart4 UART4
    - pin_tx pin_h13 af=8
    - pin_rx pin_h14 af=8
    - pin_rx pin_i09 af=8
  - tim6_ch1: not in data
  ~ spi6 SPI6: not described
  ~ no instances: TIM6 TIM7
  ~ ignored: ADC1 ADC2 ...
```

An instance of the description without a counterpart in the data is a
difference (`- tim6_ch1: not in data`); an instance of the data that the
chip does not select is information (`~ spi6 SPI6: not described`).

The tests of the comparison, on inline fixtures and without network:

```
python3 -I tools/hwdesc_check_tests.py
```
