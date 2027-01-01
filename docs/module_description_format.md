# NodeFlight module description format

A module has names, types, units and ranges that the firmware, the documentation and the host tools all need. The description file `<file>.nfmod` beside the C file `<file>.c` holds them once.

```mermaid
flowchart LR
  D["arithmetic.nfmod"]
  U["units.nfunits"]
  D --> G["Generator<br/>moddesc"]
  U --> G
  G --> C["C declarations<br/>names, types, modes"]
  G --> R["Module reference"]
  G --> K["Copies for host tools<br/>catalog, /int/modules"]
  S["arithmetic.c"] --> F["Firmware"]
  C --> F
  classDef a fill:#fff3c4,stroke:#b8962e
  classDef t fill:#eaf1fa,stroke:#7a9cc6
  class D,U,S a
  class G,C,R,K,F t
```

*One description, and what the build makes of it*

| Content of a description                             | In the firmware | In the files for host tools |
| ---------------------------------------------------- | :-------------: | :-------------------------: |
| Names, kinds, structural types, optional and list arguments | yes      | yes                         |
| Quantities, units, ranges, defaults                  |                 | yes                         |
| Documentation, class, warning, symbol                |                 | yes                         |

`/int/modules/` is a copy and can differ from the running firmware. Its file `build.id` names the program that it belongs to (see [Build ID](identity.md#build-id)); the NFCP class `CAP` reports what the firmware contains.

## File layout

The file is UTF-8 text in a [subset of KDL v2](#kdl-subset). The first node names the format and its version, and each further node describes one module type:

```kdl
nodeflight-modules version=2

module int_f {
    doc "Integrates a float link over time: adds in times the nominal period of the schedule on each run."
    arg schedule kind=scheduler dir=in {
        doc "Schedule that runs the integration. Its nominal period, set by its source, is the time step."
    }
    arg in kind=link type=float quantity="x" {
        doc "Value to integrate."
    }
    output out type=float quantity="x*time" {
        doc "Sum of in * period over all runs, starting at 0. Never reset."
    }
}
```

The file name without `.nfmod` is a C identifier and unique across the source tree.

## Nodes

| Node                 | Argument    | Properties                                       | Children, in this order | Count |
| -------------------- | ----------- | ------------------------------------------------ | ----------------------- | ----- |
| `nodeflight-modules` | none        | `version=2`                                      | none                    | once, first |
| `module`             | name        | `privileged`                                     | `doc`, `class`, `warning`, `symbol`, then `arg`, then `output` | any |
| `arg`                | name        | by [kind](#kinds-and-structural-types)           | `doc`                   | 0 to 16 per module |
| `output`             | name        | `type`, `size`, `quantity`, `unit`, `min`, `max` | `doc`                   | any |
| `doc`                | text        | none                                             | none                    | exactly one per `module`, `arg` and `output` |
| `class`              | `dangerous` | none                                             | none                    | at most one |
| `warning`            | text, one line | none                                          | none                    | at most one |
| `symbol`             | name        | `when=param`                                     | none                    | see [Symbol format](symbol_format.md) |

| Item            | Rule                                                                                       |
| --------------- | ------------------------------------------------------------------------------------------ |
| Module name     | Second word of a `mod` line, unique across the source tree                                 |
| Argument order  | Order of the words after the module type on a `mod` line                                   |
| Output order    | Order in which the init function registers the outputs                                     |
| Names           | C identifiers; those of the arguments and those of the outputs are unique within a module  |
| `class dangerous` | Tools mark the module and each graph that contains it. Another class is an error, so that no reader drops a danger silently |
| `warning`       | Effect of the module. Tools show it and ask for a confirmation before they add the module  |
| `privileged=#true` | The loader takes the storage from the [memory of the kernel](system/memory.md#heap), not from that of the stage. Required for a module that gives the firmware a function pointer in its storage, or that serves several stages |

The generator also reads version 1, which has no `class`, `warning`, `symbol`, `size`, `list`, `any_stage`, `instance` and `privileged`, and no types `arming` and `heartbeat`.

## Kinds and structural types

The kind of an argument is the kind of word that a `mod` line gives. The structural type is what the firmware checks for that word.

| `kind=`      | Word of the `mod` line          | Structural type                                | Constant in C                  |
| ------------ | ------------------------------- | ---------------------------------------------- | ------------------------------ |
| `peripheral` | Tag of a `per` line             | `type=any\|gpio\|serial\|pwm\|spi`             | `MD_ARG_TYPE_PERIPHERAL`, `PP_*` |
| `scheduler`  | Name of a `sch` line            | `dir=in\|out`                                  | `MD_ARG_TYPE_SCHEDULER`, `SC_DIR_*` |
| `link`       | `<instance>.<output>`, `@<var>` | `type=float\|bool\|int\|arming\|heartbeat`     | `MD_ARG_TYPE_LINK`, `LK_TYPE_*` |
| `const`      | Number, `true` or `false`       | `type=float\|bool\|int`                        | `MD_ARG_TYPE_CONST`, `LK_TYPE_*` |
| `string`     | Any word                        | none                                           | `MD_ARG_TYPE_STRING`           |

`kind`, `type` and `dir` are required where the table has them. An output has a type of a link. The other properties of an `arg`:

| Property                  | `peripheral` | `scheduler` | `link` | `const` | `string` | Meaning                                |
| ------------------------- | :-: | :-: | :-: | :-: | :-: | ------------------------------------------------------- |
| `optional=#true`          | yes | yes | yes | yes | yes | The `mod` line can give `-`                             |
| `list=0`, `list=1`        |     |     | yes |     |     | [Takes the remaining words](#lists)                     |
| `size`                    |     |     | yes |     |     | [Vector](#vectors)                                      |
| `quantity`, `unit`        |     |     | yes | yes |     | [Physical quantity](#quantities)                        |
| `min`, `max`              |     |     | yes | yes |     | [Range](#ranges-and-defaults)                           |
| `default`                 |     |     |     | yes |     | [Default](#ranges-and-defaults)                         |
| `downsample`              |     |     | yes |     |     | [Reads single samples](#rates)                          |
| `any_stage=#true`         |     | yes |     |     |     | With `dir=in`: accepts a schedule of an earlier stage too |
| `instance=<module>`       |     |     |     |     | yes | [Names an instance of another module](#names-of-instances) |
| `rate`                    | yes | yes |     |     |     | [Rate of a source](#rates), or [of shared hardware](#use-of-shared-hardware) |
| `factor`, `mode`, `edge`  | yes |     |     |     |     | [Use of shared hardware](#use-of-shared-hardware)       |

Any other property is an error.

| Type              | Meaning                                                                                      |
| ----------------- | -------------------------------------------------------------------------------------------- |
| `dir=in`          | The module runs on each run of the schedule. With several, it runs on each of them; the first writes the outputs |
| `dir=out`         | The module is the source of the schedule: it sets the nominal period and triggers the runs. A schedule has one source |
| `type=any`        | Accepts a peripheral of every type                                                           |
| `type=arming`     | [Permit to arm](modules/arming.md#arming-gate)                                               |
| `type=heartbeat`  | [Time of issue that shows whether a schedule runs](modules/arming.md#heartbeat-of-a-schedule) |

`arming` and `heartbeat` come from an output only: a constant or a `var` cannot have them, and they do not connect to each other.

### Lists

`list=<least>` on the last `arg` of a module, a `link`, takes the remaining words of the `mod` line: zero or more with `list=0`, one or more with `list=1`. All links have the type and the quantity of the argument. A list is not `optional`.

### Names of instances

`instance=<module>` on a `string`, which is not `optional`, says that the word is the name of an instance of this module:

```kdl
arg recorder kind=string instance=recorder {                    // rec_f
```

| Subject      | Rule                                                                                  |
| ------------ | ------------------------------------------------------------------------------------- |
| `<module>`   | Another module of the same file. Each of its instances has a name                     |
| Order        | The `mod` line of the instance stands before the line that names it, in the same stage. Other lines can stand between them |
| Module with `instance` | It has no schedule with `dir=in`, and no other module names its instances: host tools write its lines after all others of the stage |
| Without use  | An instance that no such line names has no effect, such as a recorder without values. Host tools report it |

The module itself checks the order during the load. Host tools use the property to write the lines in this order.

### Vectors

`size=<n>` with `type=float` puts 2 to 16 numbers on one link, such as the coefficients of a filter:

```kdl
output coef type=float size=4 quantity="notch_coef" {
    doc "Coefficients for notch_apply_f: S, C, k and m."
}
```

| Subject       | Rule                                                                                 |
| ------------- | ------------------------------------------------------------------------------------ |
| Connection    | Only equal sizes connect: the size is part of the type                               |
| `quantity`    | Applies to each number                                                               |
| `min`, `max`, `downsample` | Not together with `size`                                                |
| Readers       | Modules only: no `var`, monitor, recorder or simulation                              |
| Schedule      | Reader and writer run on the same schedule. On another one, the reader could take a half updated vector. Host tools check this, the firmware does not |

## Rates

Two properties tell a tool how a module relates to the rate of a schedule. The firmware does not check them.

| Property            | On                        | Meaning                                                                |
| ------------------- | ------------------------- | ---------------------------------------------------------------------- |
| `rate=<number>`     | `scheduler` with `dir=out` | Nominal rate in Hz, above 0, of a source whose rate is fixed by the module. A source that takes its rate from an argument has none |
| `downsample=#true`  | `link`                    | The input is meant to read single samples of a faster source, as that of `print_f` |

Without `downsample`, a tool warns when the source of the link runs on a faster schedule: values are lost, and fast changes appear as slow ones. The input of a low-pass filter does not get `downsample`, since on a slower schedule it reads single samples before it filters.

## Use of shared hardware

The channels of one timer share its rate, and pins can share an interrupt. A module states what it asks of such hardware, and the [peripheral type](peripheral_descriptions.md#shared-hardware) what is shared. A tool then finds two modules that exclude each other before the load. In the firmware the driver refuses the load, for example with `Other rate on tim3`.

| Property | With        | Value                                                                       |
| -------- | ----------- | --------------------------------------------------------------------------- |
| `rate`   | `type=pwm`  | Rate in Hz that the module sets: a number above 0, or the name of an argument with `kind=const type=int`, not optional |
| `factor` | `type=pwm`  | Multiplies the argument named in `rate` to give Hz, above 0, 1 without it   |
| `mode`   | `type=pwm`  | `capture`: the module also captures the signal on the pin                   |
| `edge`   | `type=gpio` | `#true`: the module waits for an edge on the pin                            |

```kdl
arg pwm_out kind=peripheral type=pwm rate=50 {                  // servo
arg timer kind=peripheral type=pwm rate=frequency {             // sch_timer
arg pwm kind=peripheral type=pwm rate=rate factor=1000 {        // dshot, rate in kbit/s
arg int kind=peripheral type=gpio edge=#true {                  // motion_mpu6000
```

Limits of the check:

- A module without the property is not compared.
- Equal rates are necessary, not sufficient: a module can need a finer resolution than the first one has set up, or a rate that the timer does not have.
- All `dshot_bidir` on one timer also need the same schedule. Only the documentation of the module says so.

## Quantities

`quantity="<expression>"` tells what a float or int value is: an angle, a time, a dimensionless number. Tools connect only values whose quantities fit. The firmware checks structural types only and stores each value in the unit of its quantity, listed in [Units](module_descriptions.md#1-units). A bool, a permit to arm and a heartbeat have no quantity.

### Expressions

One or more factors, joined by `*` or `/` without spaces, in a quoted string:

| Factor                        | Examples                 | Meaning                                    |
| ----------------------------- | ------------------------ | ------------------------------------------ |
| Quantity of `units.nfunits`   | `time`, `angle/time`     | That quantity                              |
| `1`, as the first factor      | `1`, `1/time`            | Dimensionless; a frequency in Hz           |
| Variable, one lowercase letter | `x`, `x*time`, `x/y`    | Any quantity, the same wherever the letter stands |

A variable makes a module generic, and each instance binds it anew:

| Module     | Input | Output   | Effect                                                              |
| ---------- | ----- | -------- | ------------------------------------------------------------------- |
| `add_f`    | `x`   | `x`      | All inputs have one quantity, and the output has it too             |
| `int_f`    | `x`   | `x*time` | The output is the input times a time                                |
| `sim_in_f` | none  | `x`      | Free variable: takes the quantity of what the output feeds          |

Each variable of an output appears in an argument, or is the whole quantity of an output of the module, as `quantity="x"`. The outputs of a module share a free variable. Any other variable is the error `Unbound variable <letter>`.

The command of an actuator, such as the value of a servo, is dimensionless with the range −1 to 1.

### Unit of an angular velocity

`unit="Hz"` or `unit="rpm"` on a `float` with `quantity="angle/time"` names the unit in which host tools show and take the value, such as the cut-off frequency of a filter:

```kdl
arg cutoff kind=const type=float quantity="angle/time" unit="Hz" {
    doc "Cut-off frequency at -3 dB."
}
```

| Place                                                | Unit                                          |
| ---------------------------------------------------- | --------------------------------------------- |
| Netlist, firmware, NFCP, `min`, `max`, `default`     | rad/s: 1 Hz is 2π rad/s, 1 rpm is 2π/60 rad/s |
| Host tools                                           | That of `unit`; rad/s without it              |
| `doc`                                                | None named, since tools show it beside the value. A limit is a share of the rate of the schedule |

`unit` does not change which outputs fit an input. It also goes with `size`.

### Units file

`src/core/units.nfunits` defines the quantities:

```kdl
nodeflight-units version=1

unit time symbol="s" {
    doc "Time, in seconds."
}
```

| Node               | Argument                                     | Properties                       | Children |
| ------------------ | -------------------------------------------- | -------------------------------- | -------- |
| `nodeflight-units` | none                                         | `version=1`                      | none     |
| `unit`             | Name: C identifier of two letters or more, unique | `symbol`, that of the unit, as `m/s²` | `doc` |
| `doc`              | The quantity and its unit, in one sentence   | none                             | none     |

The quantities are independent names: `acceleration` is not derived from `time`. An entry is added when the first module needs it.

## Ranges and defaults

| Property       | On                               | Effect                                                             |
| -------------- | -------------------------------- | ------------------------------------------------------------------ |
| `min`, `max`   | `const`                          | A tool rejects a word outside the inclusive range                  |
| `min`, `max`   | `link`, output                   | Documented range of the values                                     |
| `default`      | `const` without `optional`       | The value that a tool writes when the source leaves the argument out |

- Each of `min` and `max` is optional. They are integers for an int, and `min` is at most `max`.
- `default` has the type of the argument and lies within the range.
- The firmware checks no range and has no defaults: a `mod` line gives every word, `-` for an optional argument that is left out.

## Documentation

`doc` is plain text in present tense, one or a few sentences: what the item is or does, and the behaviour that a configuration depends on, such as rates, start values, clamping and the effect of `-`. It names the unit where the quantity does not. Words in backquotes are code, as in Markdown.

## KDL subset

All description files use this subset of [KDL v2](https://kdl.dev). `builddef/lib/kdl.py` parses it and names the construct of an error.

| Part        | Accepted                                                                                 | Rejected                                          |
| ----------- | ---------------------------------------------------------------------------------------- | ------------------------------------------------- |
| Node        | Bare identifier, arguments and properties, then an optional block `{ ... }`. Ends at a newline, `;`, `}` or the end of the file | Quoted names, type annotations `(t)`, line continuations `\` |
| Property    | `key=value`, a bare identifier as key, each key once per node                            | Quoted keys                                       |
| String      | Quoted, on one line, with the escapes `\"`, `\\`, `\n`, `\t`; or a bare identifier       | Raw `#"..."#`, multi-line `"""`, other escapes    |
| Number      | Decimal with optional sign, fraction and exponent; hexadecimal integer with optional sign, `0x08000000`. A fraction or an exponent makes a float | Octal, binary, `_` in numbers |
| Keyword     | `#true`, `#false`                                                                        | `#null`, `#inf`, `#nan`; bare `true`, `false`, `null`, `inf`, `nan` |
| Comment     | `//` to the end of the line                                                              | `/* */`, slashdash `/-`                           |

A string with a `/` needs quotes, since `/` ends a bare word.

## Generated declarations

For `<file>.nfmod` the build writes two files to the object directory of the target:

| File          | Content                                                                                       |
| ------------- | --------------------------------------------------------------------------------------------- |
| `<file>_md.c` | Per module, the argument array, the output array and the declaration `md_decl_t`              |
| `<file>_md.h` | Per module, the declaration, init function and storage size as `extern`, the index of each argument in `args[]`, and each `rate` of a `scheduler` argument as a float in Hz |

The names depend on whether the module is named as its file:

| Name           | `sch_decim` in `sch_decim.nfmod`         | `add_f` in `arithmetic.nfmod`   |
| -------------- | ---------------------------------------- | ------------------------------- |
| Declaration    | `sch_decim_md_sch_decim`                 | `arithmetic_md_add_f`           |
| Init function  | `sch_decim_init`                         | `arithmetic_add_f_init`         |
| Storage size   | `sch_decim_storage_size`                 | `arithmetic_add_f_storage_size` |
| Argument index | `SCH_DECIM_ARG_SCHEDULE_IN`              | `ARITHMETIC_ADD_F_ARG_IN`       |
| Rate           | `FPORT_RATE_SCHEDULE`, in `fport.nfmod`  | `<FILE>_<MODULE>_RATE_<ARG>`    |

`<file>.c` includes `<file>_md.h` relative to `src/`, so the compiler checks the init function against its declaration.

Per target, `module_index.c` holds a pointer to every declaration, sorted by module name. The loader looks up the type of a `mod` line in it, and `CAP` numbers the module types by their position. `module_index.h` defines `MD_MAX_ARGS`, the most arguments of a module type.

## Build

The generator validates every description of the target before it writes:

```
[moddesc error]: src/fundamentals/math/arithmetic.nfmod:12: Invalid type integer, expected one of float, bool, int
[moddesc error]: src/fundamentals/math/calculus.nfmod:4: Duplicate module add_f, also src/fundamentals/math/arithmetic.nfmod
```

| Fault in the C file                                       | Fails               |
| --------------------------------------------------------- | ------------------- |
| No init function                                          | Link                |
| No [`MD_STORAGE()` or `MD_NO_STORAGE()`](module_structure.md#init-function) | Link |
| Other signature of the init function                      | Compile of the file |

A generated file is written only when its content changes. A change of documentation, quantities or ranges therefore recompiles nothing.

[New modules, peripherals and chips](implementation/extending.md) lists the steps for a new module, with the registration in the `.pbb`.

### Module reference

The build copies the files of `docs/`, which `docs/docs.pbb` lists, to `out/docs/`. `builddef/lib/moddesc/moddoc.py` replaces marker lines in the copies:

| Marker | Place | Replacement |
| ------ | ----- | ----------- |
| `<!-- moddoc: units -->` | `module_descriptions.md`, once | Table of the quantities of `units.nfunits` |
| `<!-- moddoc: modules -->` | `module_descriptions.md`, once | List of all modules, by page |
| `<!-- moddoc: chapters <category> -->` | Any other page, once per category | One chapter per module |

- The category of a module is the directory of its description below `src/`, without `module/`.
- **A new category needs a marker on a page.** A new module in an existing category appears without a change of the documentation.
- The module types are those of the descriptions of every target.

```
[moddoc error]: docs: Missing marker <!-- moddoc: chapters math -->
[moddoc error]: docs/index.md:9: Duplicate marker <!-- moddoc: chapters math -->, also docs/modules/calculation.md:187
[moddoc error]: docs/new.md: Missing from the list of files of the documentation
```

### Tests

| Command                                        | Checks                                          |
| ---------------------------------------------- | ----------------------------------------------- |
| `python3 builddef/lib/moddesc/moddesc_tests.py` | Parser and generator, all description formats  |
| `python3 builddef/lib/moddesc/moddoc_tests.py` | Module reference                                |
| `src/core/test/module_test.c`                  | Order of the table of the target `test`         |
