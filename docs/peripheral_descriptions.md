# NodeFlight peripheral type descriptions

A `per` line gives a peripheral its pins and DMA streams by position. The description file `<file>.nfperiph` beside the driver `<file>.c` names these positions, the *resource slots*, and the interface that modules see.

```mermaid
flowchart LR
  M["Module argument<br>type=serial"] --> T["Peripheral type uart<br><i>uart.nfperiph</i><br>type=serial, 4 slots"]
  T --> I["Instances uart1, uart2, ...<br><i>.nfchip of the family</i>"]
  I --> R["Pins and DMA streams<br>that each slot accepts"]
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef per fill:#fff3c4,stroke:#b8962e
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  class M mod
  class T per
  class I,R hw
```

*This format describes the type. The [hardware description](hardware_descriptions.md) of the family has its instances.*

The firmware contains the name, the interface type and the number of slots. Kinds and documentation stay in the file, of which the [catalog](catalog.md) has a copy.

## File layout

UTF-8 text in the [KDL subset](module_description_format.md#kdl-subset) of the description files:

```kdl
nodeflight-peripherals version=1

peripheral uart type=serial {
    doc "UART or USART of the STM32, 8 data bits, no parity, 1 stop bit, at the baud rate of the module that uses it."
    unit storage=2 first=0
    arg pin_tx kind=pin {
        doc "TX pin, or `pin_none` for no transmission."
    }
    arg pin_rx kind=pin {
        doc "RX pin, or `pin_none` for no reception."
    }
    arg dma_tx kind=dma {
        doc "DMA stream of transmission, or `dma_none` to transmit from the interrupt."
    }
    arg dma_rx kind=dma {
        doc "DMA stream of reception. Reception uses the interrupt whichever stream is given; give `dma_none`."
    }
}
```

The file name without `.nfperiph` is a C identifier, and that of the C file and of the driver header `<file>.h`.

## Nodes

| Node                     | Argument | Properties                   | Children, in this order              | Count |
| ------------------------ | -------- | ---------------------------- | ------------------------------------ | ----- |
| `nodeflight-peripherals` | none     | `version=1`                  | none                                 | once, first |
| `peripheral`             | name     | `type`                       | `doc`, `unit`, `edge`, then `arg`    | any |
| `unit`                   | none     | `storage`, `first`, `shared` | none                                 | at most one |
| `edge`                   | none     | `shared` or `max`            | none                                 | at most one |
| `arg`                    | name     | `kind`                       | `doc`                                | one per slot |
| `doc`                    | text     | none                         | none                                 | one per `peripheral` and `arg` |

| Property           | Value                                                                                              |
| ------------------ | -------------------------------------------------------------------------------------------------- |
| `type`             | Interface: `gpio`, `serial`, `pwm` or `spi`, as in a module argument of `kind=peripheral`          |
| `kind`             | Resource of the slot: `pin` or `dma`                                                               |
| `storage`, `first` | [Numbered units](#numbered-units)                                                                  |
| `shared`, `max`    | [Shared hardware](#shared-hardware)                                                                |

- `arg` nodes are in the order of the resource words of a `per` line.
- Names are C identifiers, those of the arguments unique within the type.
- `doc` follows [Documentation](module_description_format.md#documentation). Any other property is an error.

### Numbered units

A driver that keeps a table per hardware unit, such as a UART or a timer, needs the size of the table. `unit` tells where the number of the unit is:

| Property  | Meaning                                                                                                 |
| --------- | ------------------------------------------------------------------------------------------------------- |
| `storage` | Position, from 1, of the storage argument that holds the unit in the instances of the hardware description |
| `first`   | Unit of slot 0 of the table                                                                             |

The build then defines [`PERIPHERAL_INDEX_<TYPE>_UNITS`](hardware_descriptions.md#unit-slots), the number of slots.

## Shared hardware

Some instances share hardware that has one setting. The description states it, and tools compare it with [what the modules ask for](module_description_format.md#use-of-shared-hardware). The firmware does not contain it: its drivers check the same at the load.

| Node and property      | Only with   | Meaning                                                                             |
| ---------------------- | ----------- | ----------------------------------------------------------------------------------- |
| `unit ... shared=#true` | `type=pwm` | The instances of a unit, the channels of a timer, run at one `rate` and in one `mode` |
| `edge shared=member`   | `type=gpio` | Pins with the same member in different ports, as `pin_a04` and `pin_c04`, share one interrupt: one of them at a time waits for an edge |
| `edge max=<n>`         | `type=gpio` | At most n pins at a time wait for an edge                                           |

`edge` counts only pins whose module argument has `edge=#true`.

## Generated declarations

| File          | Content                                                                                             |
| ------------- | --------------------------------------------------------------------------------------------------- |
| `<file>_md.c` | Per type, the declaration `pp_decl_t`: name, interface type, number of slots, init function, storage size |
| `<file>_md.h` | Per type, the declaration and the init function as `extern`, and the index of each slot              |

| Name           | `uart` in `uart.nfperiph` | Type `pwm_out` in `timers.nfperiph` |
| -------------- | ------------------------- | ----------------------------------- |
| Declaration    | `uart_md_uart`            | `timers_md_pwm_out`                 |
| Init function  | `uart_init`               | `timers_pwm_out_init`               |
| Storage type   | `uart_if_t`               | `timers_pwm_out_if_t`               |
| Argument index | `UART_ARG_PIN_TX`         | `TIMERS_PWM_OUT_ARG_PIN`            |

The storage type is the interface struct. `<file>.h` defines it and includes `<file>_md.h`, so the compiler checks the init function against its declaration.

## Build

```
[moddesc error]: src/platform/stm32/peripheral/uart.nfperiph:6: Invalid kind pins, expected one of pin, dma
[moddesc error]: src/management/usb/usb_vcp.nfperiph:4: Missing property type of peripheral
```

| Fault in the driver                                  | Fails                       |
| ---------------------------------------------------- | --------------------------- |
| No init function                                     | Link                        |
| Other signature of the init function                 | Compile of `<file>.c`       |
| No storage type                                      | Compile of `<file>_md.c`    |
| Option of an instance that is not of the kind of its slot | Generator of the [hardware tables](hardware_descriptions.md#build) |

The rest is as for the [module descriptions](module_description_format.md#build). [New modules, peripherals and chips](implementation/extending.md#peripheral-type) lists the steps for a new type.
