# New modules, peripherals and chips

An extension is a description file, the C code for it, and its registration in the build. The description comes first: the build generates the declarations that the C code is compiled against.

```mermaid
flowchart LR
  D["Description<br>.nfmod, .nfperiph, .nfchip"] --> B["Build"]
  C["C code"] --> B
  P["Registration<br>.pbb beside the files"] --> B
  B --> T["Tables of the firmware"]
  B --> R["Module reference"]
  B --> K["Catalog for host tools"]
  classDef a fill:#fff3c4,stroke:#b8962e
  classDef t fill:#eaf1fa,stroke:#7a9cc6
  class D,C,P a
  class B,T,R,K t
```

*The tables follow from the registered files. Only a chip also needs an entry in a central list, that of the targets.*

| Extension       | Description                                             | C code                                    | Also needed                          |
| --------------- | ------------------------------------------------------- | ----------------------------------------- | ------------------------------------ |
| Module          | [`<file>.nfmod`](../module_description_format.md)       | `<file>.c` beside it                      |                                      |
| Peripheral type | [`<file>.nfperiph`](../peripheral_descriptions.md)      | Driver `<file>.c` and `<file>.h` beside it | Instances in the `.nfchip` of each family |
| Chip            | [`chip` node in `<family>.nfchip`](../hardware_descriptions.md) | None for a chip of a known family | Target in `builddef/targets.pbb`     |

`./build.sh` builds all of it. The build stops at a mistake in a description, with the file and the line.

## Module

1. Write `<file>.nfmod`, with every argument, output and text.
2. Write `<file>.c`. It includes the generated `<file>_md.h`, declares its [storage](../module_structure.md#init-function), defines the init function of each module type and reads `args[]` by the generated constants.
3. Register both in the `.pbb` of the directory:

```
lib.merge [
    lib.lang.c.mod { src = ["${cwd}/arithmetic.c", "${cwd}/calculus.c",]; },
    lib.lang.moddesc.mod { dir = cwd; src = ["arithmetic.nfmod", "calculus.nfmod",]; },
]
```

A gate on the module then selects its description too. A [symbol file](../symbol_format.md) goes into `symbols` of the same call. A module in a new category needs a [marker](../module_description_format.md#module-reference) on a page of the documentation.

## Peripheral type

1. Write `<file>.nfperiph`, with a slot per pin and DMA stream.
2. Write `<file>.h`, which includes the generated `<file>_md.h` and defines the interface struct `<file>_if_t`, and `<file>.c` with the init function.
3. Declare the [instances](../hardware_descriptions.md#instances) in the description of each family, and list them in its chips.
4. Register the C file, and the description in `peripherals`:

```
lib.merge [
    (lib.lang.c.mod { src = ["${cwd}/host_stdio.c", ...]; }),
    (lib.lang.moddesc.mod { dir = cwd; peripherals = ["host_stdio.nfperiph",]; }),
]
```

A description in the wrong list fails with `Missing nodeflight-peripherals version=1 first`, or the same for `nodeflight-modules`.

### Interrupts

An interrupt is limited in time, with a bounded worst case execution. It has no loop and no iterator, and only these steps:

- Read the registers.
- Reset the interrupt.
- Trigger a task or a schedule, which does the rest.

A section with the interrupts off has no loop either. This is a convention: no test measures the time.

## Chip

1. Add a target to `builddef/targets.pbb`, named as the chip.
2. Add what the vendor code needs: for an STM32 the startup file and the define of the device header in `vendor/stm32/stm32.pbb`, for an nRF52 the `system_<chip>.c` and the define in `vendor/nrf/nrfx.pbb`.
3. Add the `chip` node to the description of the family, with `with` nodes for ports, DMA controllers and instances from the datasheet.
4. Where an instance differs from the one of the family, make it a [variant](../hardware_descriptions.md#variants), and pick a variant in every chip that has the instance.
5. Add [`flash` and `ram`](../hardware_descriptions.md#memory), with the document, revision and page in a comment.
6. For an STM32, [compare the chip with stm32-data](../hardware_descriptions.md#checking-against-stm32-data), and resolve each difference from the datasheet or the reference manual.

A new family registers its description with `lib.lang.hwdesc.mod { src = "${cwd}/<family>.nfchip"; }`, and its architecture names the linker script with `lib.lang.hwdesc.link { script = "..."; }`. A target without the second, as `native`, gets no memory map. The chip is the `config.variant` of the target; `chip = "<name>"` overrides it.
