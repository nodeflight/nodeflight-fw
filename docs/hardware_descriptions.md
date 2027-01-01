# NodeFlight hardware descriptions

Which pins can carry the transmit signal of a serial port depends on the chip. A hardware description `<family>.nfchip` holds these facts for a family of chips: the pins and DMA streams, every peripheral instance with the resources that it accepts, and what each chip has of them.

```mermaid
flowchart TB
  subgraph F["family"]
    direction LR
    R["Resources<br>pins, DMA streams"]
    I["Instances<br>uart1, tim1_ch1, ...<br>with the resources of each slot"]
    I --> R
  end
  subgraph C["chip"]
    W["with: ports, controllers<br>and instances of this chip"]
    M["flash, ram"]
  end
  C -->|"selects from"| F
  W --> T["Tables of the firmware"]
  M --> L["Memory map of the link"]
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  classDef out fill:#eaf1fa,stroke:#7a9cc6
  class R,I,W,M hw
  class T,L out
  style F fill:#ffffff,stroke:#d09a6a
  style C fill:#ffffff,stroke:#d09a6a
```

*A family declares everything once. A chip selects what it has and adds its memory.*

| Family      | Description                              | Chips                      |
| ----------- | ---------------------------------------- | -------------------------- |
| `stm32f4xx` | `src/target/stm32f/f4/stm32f4xx.nfchip`  | `stm32f405xg`, `stm32f411xe`, `stm32f446xe` |
| `stm32f7xx` | `src/target/stm32f/f7/stm32f7xx.nfchip`  | `stm32f722xe`, `stm32f745xg`, `stm32f746xg`, `stm32f765xi` |
| `nrf52`     | `src/target/nrf52/nrf52.nfchip`          | `nrf52840` |
| `rp2350`    | `src/target/rp2350/rp2350.nfchip`        | `rp2350a_4m`, `rp2354b` |
| `native`    | `src/target/native/native.nfchip`        | `native` (targets `native` and `test`) |

The [peripheral types](peripheral_descriptions.md) of the instances are described beside their drivers. The [catalog](catalog.md) of a deployment has a copy of the description of its family.

## Families

| Family      | Instances                                                                  | Particular                                            |
| ----------- | -------------------------------------------------------------------------- | ----------------------------------------------------- |
| `stm32f7xx` | Serial ports, SPIs and timer channels of the line, gpio on every port of the largest package, USB | TIM6 and TIM7 have no channels and no instances; TIM7 is the system time |
| `stm32f4xx` | As above                                                                   | System time on TIM7, on the F411 TIM11, which has no instance there. The CCM RAM of the F405, `ram_ccm`, is out of reach of the DMA, and nothing is placed there. PI0 and PI1 of the F405 are in the WLCSP90 package only |
| `nrf52`     | gpio on every pin, 2 serial ports, 3 SPIs, 16 PWM channels, USB            | No `dma`: each peripheral has its own. Fast signals only on the 27 pins without the note "low frequency I/O", and SPI also on P1.13 to P1.15. `uart1` has no RX. TIMER4 is the system time. `/int` is the last 128K |
| `rp2350`    | gpio on every pin, 2 serial ports, 2 SPIs, PWM channels, USB               | Pins without ports, 48 or 30. Each of the 16 DMA channels takes any request, so `channel` is the number of the transfer request. `/int` is 128K. Builds, has not run on hardware |
| `native`    | Serial port on the terminal                                                | `pin_a00` to `pin_a15` for the unit tests             |

The lines of a family have [variants](#variants) of an instance named by the lines that share it: `f72x`, `f74x`, `f76x`, `f72x_f74x`; `f405`, `f411`, `f446`, `f405_f446`.

## File layout

UTF-8 text in the [KDL subset](module_description_format.md#kdl-subset) of the description files:

```kdl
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

## Nodes

| Node                      | Arguments                   | Properties                            | Children                     |
| ------------------------- | --------------------------- | ------------------------------------- | ---------------------------- |
| `nodeflight-hardware`     | none                        | `version=1`                           | none                         |
| `family`                  | name                        | `memory`                              | `pin`, `dma`, then instances |
| `pin`                     | none                        | `name`                                | `units`                      |
| `dma`                     | none                        | `name`, `channels`                    | `units`                      |
| `units`                   | unit names                  | `members`                             | none                         |
| `<type>`, an instance     | tag, then storage arguments | `variant`                             | options                      |
| `<type>`, a pin group     | none                        | none                                  | none                         |
| `<arg>`, option of a pin  | resource                    | `af`, `complementary`                 | none                         |
| `<arg>`, option of a DMA stream | resource              | `channel`                             | none                         |
| `chip`                    | name                        | `family`                              | `with`, `flash`, `ram`       |
| `with pin`, `with dma`    | units                       | `members`                             | none                         |
| `with <type>`             | tags                        | `<tag>=<variant>`                     | none                         |
| `with <type>`, pin group  | units of `pin`              | none                                  | none                         |
| `flash`                   | none                        | `origin`, `size`, `sectors`, `l1conf` | none                         |
| `ram`                     | name                        | `origin`, `size`                      | none                         |

### Resources

A kind of resource, `pin` or `dma`, has units: the ports of the pins, or the DMA controllers. Each unit has members.

```mermaid
flowchart LR
  K["pin"] --> A["unit a"] --> A0["pin_a00 ... pin_a15<br>numbers 0 to 15"]
  K --> B["unit b"] --> B0["pin_b00 ... pin_b15<br>numbers 16 to 31"]
  K --> N["pin_none<br>no resource"]
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  classDef none fill:#eeeeee,stroke:#555555
  class K,A,B,A0,B0 hw
  class N none
```

*Kind, units and members of the pins of an STM32*

| Property   | Meaning                                                                                                     |
| ---------- | ----------------------------------------------------------------------------------------------------------- |
| `name`     | Template of the names: `<kind>_{unit}<sep>{member}`, or `<kind>_{member}`. `{member:02}` writes at least two digits. `<sep>` is one ASCII punctuation character other than a brace, a quote or a backslash, or none |
| `units`    | Names of units with the same number of members: one letter or digit each, or `""` for the single unit of a kind without units. Several nodes where the sizes differ |
| `members`  | Resources of each unit of the node                                                                          |
| `channels` | Request channels of a DMA controller, 1 to 256, 16 without it                                               |

```kdl
pin name="pin_{unit}_{member:02}" {     // pin_0_00 .. pin_0_31, pin_1_00 .. pin_1_15
    units "0" members=32
    units "1" members=16
}
```

- **Each resource is taken once,** `pin_none` and `dma_none` any number of times.
- **Numbers are those of the family.** The number of a resource is the members of the units before it, plus its member. It is the same on every chip of the family, whatever the chip leaves out. A kind has at most 65534.
- A family without `pin` and `dma` has no resources.

### Instances

| Part              | Rule                                                                                                 |
| ----------------- | ---------------------------------------------------------------------------------------------------- |
| Node name         | [Peripheral type](peripheral_descriptions.md) of the target                                          |
| First argument    | Tag for `per` lines, a C identifier, unique in the family                                            |
| Further arguments | Those of the driver macro `<TYPE>_DEF`, such as the register block and the number of the unit        |
| Children          | Options: for each slot of the type, at least one resource of its kind. The order is kept, and `CAP` reports it |

The properties of an option are the *attribute* that the driver reads:

| Property               | On           | Meaning                                                             |
| ---------------------- | ------------ | ------------------------------------------------------------------- |
| `af=<n>`               | Pin          | Alternate function, 0 to 15. Without it, the driver uses the pin as GPIO |
| `complementary=#true`  | Pin          | Complementary output CHxN of a timer channel                        |
| `channel=<n>`          | DMA stream   | Request channel, 0 to `channels` − 1                                |

`pin_none` and `dma_none` have no properties. A resource repeated for a slot with another attribute is an error, since the firmware takes the first.

**Pin group.** `<type>` without a tag declares one instance per pin of the units that a chip selects: `gpio_a00` on `pin_a00`. The type has one slot, of kind `pin`, and no other instances.

### Variants

An instance that differs between chips of the family is declared once per variant, each declaration complete:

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

- A chip picks one variant, `<tag>=<variant>`. There is no default and no merging.
- Either every declaration of a tag has a `variant`, or the tag has one declaration.
- The tag stays the same, so a `per` line does not depend on the variant.

### Chips

| Node          | Selects                                                                                           |
| ------------- | ------------------------------------------------------------------------------------------------- |
| `with pin`, `with dma` | Ports and DMA controllers by unit name. `pin_none` and `dma_none` come with the kind     |
| `with <type>` | Instances by tag, or for a pin group the ports whose pins get an instance                         |

The name of the chip is the `variant` of its targets (`builddef/targets.pbb`). A type can have several `with` nodes; an entry given twice is an error. An instance with an option on a unit that the chip lacks is an error: it needs another variant.

### Limited units

`members=<n>` of `with pin` or `with dma` gives a chip only the first n members of each unit of the node:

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

| Item                                      | On a member beyond the limit                                  |
| ----------------------------------------- | ------------------------------------------------------------- |
| Option of an instance                     | Left out. Each slot keeps at least one option                 |
| Instance of a pin group                   | Left out                                                      |
| Numbers of the resources                  | Unchanged: `pin_b00` is 16 on `small`                         |

```
[hwdesc error]: t.nfchip:33: Invalid members 17, expected 1 to 16
[hwdesc error]: t.nfchip:18: Missing option of arg pin_tx in uart1 on chip big: every pin beyond members
```

### Memory

| `memory` of the family | Images run                  | Chip nodes have               |
| ---------------------- | --------------------------- | ----------------------------- |
| `flash`                | From the flash of the chip  | One `flash` and `ram` nodes   |
| `host`                 | As a process of the build machine | Neither                 |

```kdl
chip stm32f765xi family=stm32f7xx {
    ...
    // Single bank, the default (nDBANK=1): RM0410 rev 5, page 88, table 3: sectors 0-3 32K, 4 128K, 5-11 256K
    flash origin=0x08000000 size="2M" sectors="32K*4 128K 256K*7"
    // DTCM 128K, SRAM1 368K and SRAM2 16K (RM0410 rev 5, page 77, figure 2, and page 81, 2.3)
    ram ram_tcm origin=0x20000000 size="128K"
    ram ram origin=0x20020000 size="368K"
    ram ram2 origin=0x2007c000 size="16K"
    // The upper half of the ITCM RAM (RM0410 rev 5, page 77). The MPU closes the lower one for null pointers (platform.c)
    ram ram_code origin=0x00002000 size="8K"
}
```

| Property  | Meaning                                                                                                     |
| --------- | ----------------------------------------------------------------------------------------------------------- |
| `origin`  | Address, a hexadecimal integer                                                                              |
| `size`    | `"<n>"`, `"<n>K"` or `"<n>M"`: bytes, KiB or MiB                                                            |
| `sectors` | Sector sizes in address order; `<size>*<count>` repeats one. They add up to `size`                          |
| `l1conf`  | Size of `/int`: whole sectors at the end of the flash. The last sector without it. At least one sector is left for the program |

Each node becomes a region of the linker:

| Node             | Region          | Attributes | Origin                 | Length                 |
| ---------------- | --------------- | ---------- | ---------------------- | ---------------------- |
| `ram <name>`     | `<NAME>`        | `xrw`      | `origin`               | `size`                 |
| `flash`          | `FLASH_APP`, the program | `rx` | `origin`            | The sectors before `FLASH_L1CONF` |
| `flash`          | `FLASH_L1CONF`, the disk `/int` | `rx` | After `FLASH_APP` | `l1conf`, or the last sector |

`ram ram` is required: data, heap and task stacks are in `RAM`. The other RAM regions are declared, and only the main stack and the fast code can be there. `/int` belongs to the chip and not to the deployment, so the program links without one.

`RAM_STACK` is a second name for the lowest region that adjoins `RAM` without a gap, or for `RAM` itself. `cortex_m.ld` places the main stack at its start: no RAM is below, and an MPU region there turns an overflow into a fault. On the F765 it is `RAM_TCM`. `RP2350.ld` places the main stack at the end of `RAM`, where a limit register of the core detects an overflow.

`FAST_CODE` is a second name for the region of `ram ram_code`, or for `FLASH_APP` on a chip without this node. `cortex_m.ld` places the functions with the tag `FAST_CODE` (`src/integration/fast_code.h`) there, and the FreeRTOS functions of its list, such as the task switch. On the STM32F7, this is the ITCM RAM, which has no cache: the time of this code does not depend on its address. The firmware copies it from the flash before `main()`.

## Generated files

The language `hwdesc` (`builddef/lib/hwdesc/`) writes these files per target:

| File                    | Content                                                              | Read by                                 |
| ----------------------- | -------------------------------------------------------------------- | --------------------------------------- |
| `resource_index.c`, `.h` | [Resource table](#resource-table)                                   | `src/core/resource.c`                   |
| `peripheral_index.c`, `.h` | Instances with their options, and the [unit slots](#unit-slots)   | `src/core/peripheral.c`, drivers        |
| `memory.ld`             | `MEMORY` block of the chip                                           | Link, before the script of the architecture |

The instances are sorted by the name of their type, then in the order of the description. `CAP` numbers them by their position.

```
/* memory.ld of stm32f722xe, generated, without its comments */
MEMORY
{
RAM (xrw)         : ORIGIN = 0x20000000, LENGTH = 256K
RAM_CODE (xrw)    : ORIGIN = 0x00002000, LENGTH = 8K
FLASH_APP (rx)    : ORIGIN = 0x08000000, LENGTH = 384K
FLASH_L1CONF (rx) : ORIGIN = 0x08060000, LENGTH = 128K
}
REGION_ALIAS("RAM_STACK", RAM)
REGION_ALIAS("FAST_CODE", RAM_CODE)
```

The script of the architecture places the sections into the regions: `src/target/cortex_m/linker/cortex_m.ld`, or `src/target/rp2350/linker/RP2350.ld`.

### Resource table

The table has no entry per pin. It has one per kind and one per unit, from which a name, a number and a place are computed:

| Entry | Holds                                                                                     |
| ----- | ----------------------------------------------------------------------------------------- |
| Kind  | Prefix of the names, separator, digits of the member, the units of the chip, first bit of the claims |
| Unit  | Number of member 0, members on the chip, position in the family, letter or digit          |

| Resource   | Number | Unit, by position | Member |
| ---------- | ------ | ----------------- | ------ |
| `pin_a00`  | 0      | 0                 | 0      |
| `pin_b03`  | 19     | 1                 | 3      |
| `dma_2_4`  | 12     | 1                 | 4      |

- A driver takes unit and member from `rs_get_place()` and does not decode the number.
- A claim is one bit per resource of the family, 24 bytes on the STM32F7.
- `CAP` numbers the resources kind by kind, in the order of their names, then `<kind>_none`. The generator rejects a description whose order differs from that of the names.

### Unit slots

A driver with a table per hardware unit takes its size from a macro:

```c
/* peripheral_index.h of every chip of stm32f7xx, generated, trimmed */
#define PERIPHERAL_INDEX_SPI_UNITS 6
#define PERIPHERAL_INDEX_TIMER_UNITS 14
#define PERIPHERAL_INDEX_UART_UNITS 8
```

The value is the highest unit of the type in the family, minus `first`, plus one, so every chip of a family has the same. The [`unit` node](peripheral_descriptions.md#nodes) of the peripheral type names the storage argument that holds the unit. A declaration without it fails:

```
[hwdesc error]: src/target/stm32f/f7/stm32f7xx.nfchip:26: Missing unit of uart1, expected integer >= 0 as storage argument 2
[hwdesc error]: src/target/stm32f/f7/stm32f7xx.nfchip:44: Invalid unit 'ID' of uart1, expected integer >= 0 as storage argument 2
```

## Build

The generator checks the whole file, every chip, before it writes:

```
[hwdesc error]: src/target/stm32f/f7/stm32f7xx.nfchip:20: Invalid resource dma_1_0 for pin_tx, expected kind pin
[hwdesc error]: src/target/stm32f/f7/stm32f7xx.nfchip:21: Unknown resource pin_j06 of uart1 on chip stm32f722xe
[hwdesc error]: src/target/stm32f/f7/stm32f7xx.nfchip:505: Unknown instance uart9 of uart in family stm32f7xx
[hwdesc error]: src/target/stm32f/f7/stm32f7xx.nfchip:541: Missing variant of uart5, expected uart5=<one of a, b>
[hwdesc error]: src/target/stm32f/f7/stm32f7xx.nfchip:525: Invalid sectors, total 384K, expected size 512K
[hwdesc error]: src/target/stm32f/f7/stm32f7xx.nfchip:843: Overlapping regions RAM 0x20020000-0x2007c000 and RAM2 0x2007b000-0x2007f000
```

| Subject    | Checked                                                                                                   |
| ---------- | --------------------------------------------------------------------------------------------------------- |
| Names      | Peripheral types and slots exist. Tags, variants, chips, units and regions are unique. A resource name has at most 15 characters |
| Options    | The resource is of the kind of the slot, in the family and on a unit of the chip. 1 or more per slot, at most 255 per instance |
| Selection  | `with` entries exist. A variant is picked where needed, and only there. `members` is within the unit       |
| Resources  | At most 65534 per kind, and 65536 bits of claims in total                                                 |
| Memory     | Nodes only with `memory=flash`, with one `flash` and `ram ram`. Two or more sectors that add up to the size. Regions within 32 bits, without overlap |

A register name that the chip lacks fails the compile of `peripheral_index.c`. The files are written only when their content changes, so a comment recompiles nothing.

```
python3 builddef/lib/hwdesc/hwdesc_tests.py
```

[New modules, peripherals and chips](implementation/extending.md#chip) lists the steps for a new chip, with the registration in the `.pbb`.

## Checking against stm32-data

`tools/hwdesc_check.py` compares the STM32 chips with [stm32-data-generated](https://github.com/embassy-rs/stm32-data-generated) of embassy. The data is not from ST and changes often. The check is therefore run by hand, is no part of the build, and never writes a description.

```mermaid
flowchart LR
  D["Description"] --> C["hwdesc_check.py"]
  S["stm32-data"] --> C
  C --> L["Difference"] --> M["Datasheet and reference manual decide"]
  M -->|"description wrong"| D
  M -->|"data wrong"| K["Known data errors"] --> C
  classDef a fill:#fff3c4,stroke:#b8962e
  classDef t fill:#eaf1fa,stroke:#7a9cc6
  class D,S,K a
  class C,L,M t
```

*A difference is resolved from the documents of ST, not by copying the data.*

```
python3 -I tools/hwdesc_check.py [--data <dir>] [--chip <name>]... [<family.nfchip>...]
```

| Option         | Effect                                                                                                 |
| -------------- | ------------------------------------------------------------------------------------------------------ |
| none           | Checks every chip of `src/target/stm32f/*/*.nfchip`                                                    |
| `--chip`       | Checks only the named chips                                                                            |
| `--data <dir>` | Uses an existing checkout and fetches nothing. Without it, the tool updates a sparse checkout in `~/.cache/nodeflight/stm32-data-generated` on each run, with git and network |

| Exit status | Meaning                                                        |
| ----------- | -------------------------------------------------------------- |
| 0           | No differences                                                 |
| 1           | Differences                                                    |
| 2           | Usage, data or fetch error, `[check error]: ...` on stderr     |

### Compared

A chip name stands for the parts of every package: `stm32f722xe` is `STM32F722?E`. What any package has is in the data.

| What | Description | Data |
| - | - | - |
| Ports and their pins | `with pin`, `members` | the pins of the parts |
| DMA streams | `with dma` | `DMA<c>_CH<s>` of `cores[0].dma_channels` |
| gpio | `with gpio` ports | the ports of the pins of the parts |
| Instances | the instances of the chip, variant picked | peripherals mapped by `TYPE_MAP` |
| Options | each option of an instance | pins (`pin`, `signal`, `af`) and `dma_channels` (`signal`, `channel`, `request`) of the peripheral |
| Memory | `flash` origin and `sectors`, `ram` | flash banks `BANK_*` split by `erase_size`, `ram` regions |

`TYPE_MAP` in the script maps each peripheral type to the data. A new type needs an entry, without which the script stops.

| Type | Tag | Data peripheral | Arguments |
| - | - | - | - |
| `uart` | `uart{n}` | `USART{n}`, `UART{n}` | `pin_tx`, `dma_tx`: `TX`; `pin_rx`: `RX`; `dma_rx`: none, the driver receives by interrupt |
| `spi` | `spi{n}` | `SPI{n}` | `pin_sck`: `SCK`; `pin_mosi`: `MOSI`; `pin_miso`: `MISO`; `dma_tx`: `TX`; `dma_rx`: `RX` |
| `timer` | `tim{n}_ch{c}` | `TIM{n}` | `pin`: `CH{c}`, and `CH{c}N` as `complementary=#true`; `dma`: `CH{c}` |
| `usb_vcp` | `usb_vcp` | `USB_OTG_FS` | none |

- The data can list several request channels for a stream, or several alternate functions for a pin. The description holds one, and matches when it is one of them.
- Memory compares address ranges, not names, with adjacent regions merged. For a chip with several flash layouts, one must match.

| Not compared                                         | In the report                       |
| ---------------------------------------------------- | ----------------------------------- |
| `pin_none`, `dma_none`, `usb_vcp2`                   | nothing                             |
| Peripherals outside `TYPE_MAP`, as I2C and ADC       | One `ignored:` line per chip        |
| Timers without channels, TIM6 and TIM7               | One `no instances:` line            |
| Signals that no slot takes, as `CTS` and `NSS`       | nothing                             |

### Output

| Marker | Meaning |
| - | - |
| `-` | In the description, not in the data |
| `+` | In the data, not in the description |
| `~` | Information, not counted as a difference |

The options are written as in the description, so a line can be copied into it. A report, abridged:

```
data stm32-data-generated 51b3a9b (/home/user/.cache/nodeflight/stm32-data-generated)
chip stm32f746xg (src/target/stm32f/f7/stm32f7xx.nfchip): STM32F746BG STM32F746IG STM32F746NG STM32F746VG STM32F746ZG
  ports
    - port k: pins 08-15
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

### Known data errors

`KNOWN_DATA_ERRORS` in the script lists differences that errors of the data cause, each confirmed against the documents of ST. The report has them as information, also when the data no longer has the error; the entry can then leave the list.

| Chips | Instance | Line | Reason |
| - | - | - | - |
| `stm32f745xg` | `ports` | `- port i: pins 12-15` | The STM32F745Bx and STM32F745Nx have these pins (DS10916 rev 5, table 2, page 16). The data has no part of them. |
| `stm32f745xg`, `stm32f746xg` | `spi2` | `+ dma_tx dma_1_6 channel=9`, `+ dma_rx dma_1_1 channel=9` | The F74x selects channels 0 to 7, `CHSEL[2:0]` (RM0385 rev 9, 8.5.5, page 251), and its request map has no channel 9 (tables 25-26, pages 230-231). The data has the channel 9 requests of the F76x map (RM0410 rev 5, table 27, page 252). |
| `stm32f745xg`, `stm32f746xg` | `spi4` | `+ dma_tx dma_2_2 channel=9` | As above, RM0410 rev 5, table 28, page 253. |

The tests need no network:

```
python3 -I tools/hwdesc_check_tests.py
```
