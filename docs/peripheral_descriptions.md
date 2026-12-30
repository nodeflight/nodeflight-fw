# NodeFlight peripheral type descriptions

Each peripheral driver C file has a description file beside it: `uart.nfperiph`
describes the peripheral type `uart` of `uart.c`. A description gives the
peripheral type, the interface type it implements, and its resource
arguments: names, resource kinds and documentation.

The descriptions are the source of the peripheral type declarations of the
firmware: the build generates the `pp_decl_t` of each type from them (see
[Generated declarations](#generated-declarations)). The firmware contains
the name, the interface type and the number of arguments; the argument names
become constants of the generated header, and the kinds and documentation
stay in the descriptions. The build copies the descriptions of
the types a target contains to the [catalog](catalog.md) of each deployment
of that target, not to `out/<target>/` or to the internal disk.

The peripheral instances of a chip (`uart3` and the resources each argument
accepts) are not described here: they are declared in the hardware
description of its family, see
[Hardware descriptions](hardware_descriptions.md).

## File layout

A description file is UTF-8 text in the KDL subset of
[Module description format](module_description_format.md#kdl-subset). The
first node names the format and its version. Each further node describes one
peripheral type of the C file of the same name.

```kdl
// Peripheral type of uart.c, see docs/peripheral_descriptions.md
nodeflight-peripherals version=1

peripheral uart type=serial {
    doc "UART or USART of the STM32, 8 data bits, no parity, 1 stop bit, at the baud rate of the module that uses it."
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

The file name without `.nfperiph` is a C identifier, the prefix of the generated
C names, and is the name of the C file and of the driver header `<file>.h`
beside it.

## Nodes

| Node                     | Arguments | Properties  | Children              |
| ------------------------ | --------- | ----------- | --------------------- |
| `nodeflight-peripherals` | none      | `version=1` | none                  |
| `peripheral`             | name      | `type`      | `doc`, `unit`, `edge`, then `arg`s |
| `unit`                   | none      | `storage`, `first`, `shared` | none |
| `edge`                   | none      | `shared` or `max` | none            |
| `arg`                    | name      | `kind`      | `doc`                 |
| `doc`                    | text      | none        | none                  |

- `nodeflight-peripherals` is the first node of the file, once.
- `peripheral` takes the peripheral type name, the node name of its
  instances in the hardware descriptions. Its `type` is the interface type it implements:
  `gpio`, `serial`, `pwm` or `spi`, the `type` of a module argument of
  `kind=peripheral` that accepts it (`PP_GPIO`, `PP_SERIAL`, `PP_PWM`,
  `PP_SPI`).
- `arg` nodes are the resource slots, in the positional order of the
  resource words of a `per` line after the instance tag. A type without
  resources has no `arg`.
- `kind` of an `arg` is the kind of resource the slot takes: `pin` (the
  resources `pin_*`) or `dma` (the resources `dma_*`).
- Names of peripheral types and arguments are C identifiers. The names of
  the arguments of a peripheral type are unique within it. Any other
  property is an error.
- Every `peripheral` and `arg` has exactly one `doc`, written as in
  [Module description format](module_description_format.md#documentation).
- `unit`, at most one, after `doc`: the instances are numbered hardware
  units (UART3, TIM4), and the driver keeps a table per unit. `storage` is the
  position, from 1, of the storage argument of an instance in the hardware
  description that holds its unit (the arguments of `<TYPE>_DEF`); `first` is
  the unit of slot 0 of the table. The hardware tables then define
  `PERIPHERAL_INDEX_<TYPE>_UNITS`, the number of slots, in
  `peripheral_index.h` (see
  [Hardware descriptions](hardware_descriptions.md#unit-slots)). A type
  without `unit` has no table per unit.

  ```kdl
  peripheral timer type=pwm {
      doc "..."
      // TIMER_DEF(timer, channel, irq): timers[] of timer.c is indexed by timer - 1
      unit storage=1 first=1 shared=#true
      arg pin kind=pin {
          ...
  ```
- `shared` of `unit` and the node `edge` describe
  [shared hardware](#shared-hardware).

## Shared hardware

Instances of a type can share hardware that has one setting. The description
states it for the tools, which compare it with what the modules ask for (see
[Use of shared hardware](module_description_format.md#use-of-shared-hardware)).
The firmware does not contain it: its drivers check the same at the load.

- `shared=#true` of `unit`, only with `type=pwm`: the instances of one unit,
  the channels of a timer, run at one rate and in one `mode`. Two modules on
  the same unit fit together only with an equal `rate` and the same `mode`.
  `#false` without it.
- `edge`, at most one, after `unit`, only with `type=gpio`: the limit of the
  edge interrupts. It counts only the pins whose module argument has
  `edge=#true`, not other inputs, outputs and chip selects. It has one of two
  properties:
  - `shared=member`: the pins with the same member in different units
    (`pin_a04` and `pin_c04`, see
    [Hardware descriptions](hardware_descriptions.md)) share one interrupt,
    and one of them at a time waits for an edge.
  - `max=<n>`, an integer of 1 or more: at most n pins at a time wait for an
    edge.

  Without `edge`, no limit is described.

The firmware does not check `kind`: a `per` line is checked against the
resource lists of the instance. The generator of the hardware tables checks
that every option of an argument is a resource of its kind.

## Generated declarations

The language `moddesc` (`builddef/lib/moddesc/`) generates, for each
peripheral type description `<file>.nfperiph` of a target, two files in the
object directory of the target, at the path of `<file>.c` below it
(`build/<target>/nodeflight/src/platform/stm32/peripheral/uart_md.c`):

- `<file>_md.c`: per peripheral type, `const pp_decl_t <file>_md_<type>`
  with the name, `PP_*` of `type`, the number of arguments as `num_rscs`,
  the init function and the size of the storage type as `storage_size`. It
  includes `<file>.h` of the source tree, relative to `src/`, for the
  storage type.
- `<file>_md.h`: per peripheral type, `extern const pp_decl_t
  <file>_md_<type>;`, the declaration of its init function, and the index of
  each argument in the resources of the interface (`if_header_t.rscs`).

| Name           | Type named as its file (`uart` in `uart.nfperiph`) | Other type (`pwm_out` in `timers.nfperiph`) |
| -------------- | -------------------------------------------------- | ------------------------------------------- |
| Declaration    | `uart_md_uart`                                     | `timers_md_pwm_out`                         |
| Init function  | `uart_init`                                        | `timers_pwm_out_init`                       |
| Storage type   | `uart_if_t`                                        | `timers_pwm_out_if_t`                       |
| Argument index | `UART_ARG_PIN_TX`                                  | `TIMERS_PWM_OUT_ARG_PIN`                    |

The init function is declared with the type `pp_init_t` of
`src/core/peripheral.h`; `<file>.c` defines it, not `static`. The storage
type is the interface struct, which starts with the `if_*_t` header of the
interface type; `<file>.h` defines it, as the generated `<file>_md.c` takes
its size. `<file>.h` includes `<file>_md.h` relative to `src/`
(`#include "platform/stm32/peripheral/uart_md.h"`), so `<file>.c`, which
includes `<file>.h`, is compiled against the declaration of its init
function, and the generated `peripheral_index.c` sees the declaration and
the argument indices. All peripheral types are named as their file.

## Build

The generator validates each description before it writes anything, and
fails the build with messages of the form

```
[moddesc error]: src/platform/stm32/peripheral/uart.nfperiph:6: Invalid kind pins, expected one of pin, dma
[moddesc error]: src/usb/usb_vcp.nfperiph:4: Missing property type of peripheral
```

A peripheral type without its init function in the C file fails the link;
an init function whose signature differs from `pp_init_t` fails the compile
of its C file; a missing storage type fails the compile of `<file>_md.c`.
The generated files are written as those of the module descriptions: only
on a change of their content, with `restat`, so a change of documentation
recompiles nothing. See [Module description format](module_description_format.md#build).

### Registration

Each driver registers its descriptions in its `.pbb`, in `peripherals` of
`lib.lang.moddesc.mod`, beside its `lib.lang.c.mod`, so the gating of the
driver selects its description too:

```
lib.merge [
    (lib.lang.c.mod { src = ["${cwd}/host_stdio.c", ...]; }),
    (lib.lang.moddesc.mod { dir = cwd; peripherals = ["host_stdio.nfperiph",]; }),
]
```

`src` of the same call takes module descriptions, which are a different
format; a description in the wrong list fails with
`Missing nodeflight-peripherals version=1 first` or
`Missing nodeflight-modules version=1 first`.

The tests of the parser and the generator, which cover both formats:

```
python3 builddef/lib/moddesc/moddesc_tests.py
```

## Adding a peripheral type

1. Write the description `<file>.nfperiph`, the C file `<file>.c` and the header
   `<file>.h` beside it. The header includes `<file>_md.h` and defines the
   storage type `<file>_if_t`; the C file includes the header and defines
   the init function, named as in
   [Generated declarations](#generated-declarations). It indexes the
   resources with the generated constants.
2. Register the C file in `lib.lang.c.mod` and the description in
   `peripherals` of `lib.lang.moddesc.mod`, in the `.pbb` of the driver.
3. Declare the instances of the type in the hardware description of each
   family, and list them in its chips
   ([Hardware descriptions](hardware_descriptions.md)).
4. Run `./build.sh`.
