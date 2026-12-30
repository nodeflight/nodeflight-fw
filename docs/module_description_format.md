# NodeFlight module description format

Each module C file has a description file beside it: `arithmetic.nfmod`
describes the module types `add_f`, `sub_f`, `mul_f`, `div_f`, `neg_f` and `map_f` of
`arithmetic.c`. A description gives the module, its arguments and its
outputs: names, kinds, structural types, quantities, ranges, defaults and
documentation, and a warning for a module that needs one. Host tooling reads them: a catalog of modules, a compiler of
configurations, a language server that shows argument names beside the
positional words of a `mod` line. The reference of the module types, generated
from the descriptions, is [Modules](module_descriptions.md).

The descriptions are the source of the module declarations of the
firmware: the build generates the C declarations of the module types from
them (see [Generated declarations](#generated-declarations)). The firmware
contains the names, kinds, structural types and modes; quantities, ranges,
defaults, documentation, classes and warnings stay in the descriptions. The build copies the
descriptions of the modules a target contains, and `units.nfunits`, the
quantities they name, to `out/<target>/modules/` and to `/int/modules/` of
each deployment of that target, and to its [catalog](catalog.md). The NFCP capability
class (`CAP`) reports what the firmware contains; `/int/modules/` is a
separate copy and can differ from it. `/int/modules/build.id` names the program
that the copy belongs to, see [Build ID](identity.md#build-id).

Peripheral drivers have descriptions beside them too, in a format of their
own (`nodeflight-peripherals`), from which the build generates the
peripheral type declarations: see
[Peripheral type descriptions](peripheral_descriptions.md). Each family of
chips has a hardware description (`nodeflight-hardware`), from which the
build generates the peripheral instances and resources of its chips: see
[Hardware descriptions](hardware_descriptions.md).

## File layout

A description file is UTF-8 text in a subset of [KDL v2](https://kdl.dev)
(see [KDL subset](#kdl-subset)). The first node names the format and its
version. Each further node describes one module type of the C file of the
same name.

```kdl
// Module descriptions of calculus.c, see docs/module_description_format.md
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

A file describes the module types that its C file implements: each module
type needs its init function in the C file. The file name without `.nfmod` is a
C identifier, the prefix of the generated C names, and unique across the
source tree: the copies in `modules/` are flat.

## Nodes

| Node                 | Arguments   | Properties       | Children                    |
| -------------------- | ----------- | ---------------- | --------------------------- |
| `nodeflight-modules` | none        | `version=2`      | none                        |
| `module`             | name        | none             | `doc`, `class`, `warning`, `symbol`s, then `arg`s, then `output`s |
| `arg`                | name        | by kind, below   | `doc`                       |
| `output`             | name        | `type`, `size`, `quantity`, `unit`, `min`, `max` | `doc` |
| `doc`                | text        | none             | none                        |
| `class`              | `dangerous` | none             | none                        |
| `warning`            | text        | none             | none                        |
| `symbol`             | name        | `when=param`     | none                        |

- `nodeflight-modules` is the first node of the file, once.
- `module` takes the module type name: the second word of a `mod` line.
  Module type names are unique across the source tree.
- `arg` nodes are in the positional order of the words after the module type
  on a `mod` line. A module has at most 16 `arg` nodes (`MD_MAX_ARGS`).
- `output` nodes are in the order of the outputs that the init function
  registers with `lk_register()`. A link names an output
  `<instance>.<name>`.
- Names of modules, arguments and outputs are C identifiers. The names of
  the arguments and of the outputs of a module are unique within it.
- Every `module`, `arg` and `output` has exactly one `doc`.
- `class` and `warning` are optional, each at most once, and independent of
  each other. `dangerous` is the only class: tools mark such a module, and each
  graph that contains it. Any other class is an error, so that no reader drops
  a danger silently.
- `warning` states the effect of the module, on one line. Tools show it and ask
  for a confirmation before they add the module to a graph.
- `symbol` names the shape that tools draw for the module, optional: see
  [Symbol format](symbol_format.md).

Version 1 of the format has no `class`, no `warning`, no `symbol`, no `size`, no `list` and neither of the types
`arming` and `heartbeat`; they are errors there. The generator reads both versions.

## Kinds and structural types

The kind of an argument is the kind of word a `mod` line gives for it. The
structural type is what the firmware checks for that word: `MD_ARG_TYPE_*`
and the subtype of `md_arg_decl_t`, which the generated declaration holds.

| `kind=`      | Word of the `mod` line         | Structural type            | `MD_ARG_TYPE_*` and subtype     |
| ------------ | ------------------------------ | -------------------------- | ------------------------------- |
| `peripheral` | tag of a `per` line            | `type=any\|gpio\|serial\|pwm\|spi` | `PERIPHERAL`, `PP_NONE`, `PP_GPIO`, ... |
| `scheduler`  | name of a `sch` line           | `dir=in\|out`              | `SCHEDULER`, `SC_DIR_IN`, `SC_DIR_OUT` |
| `link`       | `<instance>.<output>`, `@<var>` | `type=float\|bool\|int\|arming\|heartbeat` | `LINK`, `LK_TYPE_*`       |
| `const`      | number, `true` or `false`      | `type=float\|bool\|int`    | `CONST`, `LK_TYPE_*`            |
| `string`     | any word                       | none                       | `STRING`                        |

- `scheduler dir=in`: the module runs on each run of the schedule (it
  registers as a client). `dir=out`: the module is the source of the
  schedule; it sets the nominal period and triggers the runs. A schedule has
  one source.
- With more than one `dir=in`, the module runs on
  each of the schedules. The first one writes the outputs, and host tools take
  the module as run by it.
- `type=any` of a peripheral accepts a peripheral of every type.
- `optional=#true` on an `arg` makes it optional (`MD_ARG_MODE_OPTIONAL`): the
  `mod` line may give `-` to leave it out. Without it the argument is normal.
- `list=<least>` on the last `arg` of a module, a `link`, makes it a list: it
  takes the remaining words of the `mod` line, zero or more with `list=0`
  (`MD_ARG_MODE_LIST`), one or more with `list=1`
  (`MD_ARG_MODE_LIST_NONEMPTY`). All links have the type and the quantity of the argument. A list is not
  `optional`.
- An output has the structural type of a link
  (`type=float|bool|int|arming|heartbeat`).
- `type=arming` is a permit to arm, see [Arming](modules/arming.md#arming-gate). It
  comes from an output only: no constant and no `var` has the type, so
  `@<var>` does not fit it either.
- `type=heartbeat` is a time of issue that shows whether a schedule runs, see
  [Heartbeat of a schedule](modules/arming.md#heartbeat-of-a-schedule). As
  `arming`, it comes from an output only. The two types do not connect.

| Kind         | Properties of `arg`                                                  |
| ------------ | -------------------------------------------------------------------- |
| `peripheral` | `kind`, `type`, `optional`, `rate`, `factor`, `mode`, `edge`         |
| `scheduler`  | `kind`, `dir`, `rate`, `optional`                                    |
| `link`       | `kind`, `type`, `size`, `quantity`, `unit`, `min`, `max`, `downsample`, `optional`, `list` |
| `const`      | `kind`, `type`, `quantity`, `unit`, `min`, `max`, `default`, `optional` |
| `string`     | `kind`, `optional`                                                   |

`kind`, `type` and `dir` are required where listed. Any other property is an
error.

### Vectors

`size=<n>` on a `link` argument or an output with `type=float` makes it a vector:
2 to 16 numbers on one link, such as the coefficients of a filter.

```kdl
output coef type=float size=4 quantity="notch_coef" {
    doc "Coefficients for notch_apply_f: S, C, k and m."
}
```

- Without `size`, a link is one value. `size=1` is an error.
- The structural type is `LK_TYPE_FLOAT_VECTOR(<n>)`. The size is part of it, so
  the firmware connects only equal sizes.
- `quantity` is that of each number. `min`, `max` and `downsample` do not go with
  `size`.
- A constant and a `var` have no size, so `@<var>` does not fit a vector. A
  monitor, a recorder and a simulation do not read one.
- The module that reads a vector runs on the schedule of the module that writes
  it. On another schedule it could read a half updated vector. The firmware does
  not check this; host tools do.

## Rates

Two properties tell a tool how a module relates to the rate of a schedule. The
firmware does not check them.

- `rate=<number>` on a `scheduler` argument with `dir=out` is the nominal rate
  of the schedule in Hz, an integer or a float above 0. It is for a source
  whose rate is fixed by the module, such as a sensor. A source that takes its
  rate from a `const` argument has no `rate`.
- `downsample=#true` on a `link` argument marks an input that is meant to read
  single samples of a faster source, as `print_f` does. Without it, a tool
  warns when the source of the link runs on a faster schedule than the module:
  the values between two runs are lost, and faster changes appear as slower
  ones.

The input of a low-pass filter does not get `downsample`. On a slower schedule
it reads single samples before it filters.

## Use of shared hardware

The channels of one timer share its rate, and pins can share an interrupt. On
an argument of `kind=peripheral`, a module states what it asks of such
hardware, so that a tool finds two modules that exclude each other before the
load. The firmware does not read these properties: the driver refuses the load,
for example with `Other rate on tim3`. The peripheral type states what is
shared, see [Peripheral type descriptions](peripheral_descriptions.md#shared-hardware).

| Property | With        | Value                                                      |
| -------- | ----------- | ---------------------------------------------------------- |
| `rate`   | `type=pwm`  | Rate in Hz that the module sets: a number above 0, or the name of an argument of the module with `kind=const type=int`, not optional |
| `factor` | `type=pwm`  | Number above 0 by which the argument named in `rate` is multiplied to give Hz. 1 without it. Only beside a `rate` that names an argument |
| `mode`   | `type=pwm`  | `capture`: the module also captures the signal on the pin. Without it, the module only drives the pin |
| `edge`   | `type=gpio` | `#true`: the module waits for an edge on the pin            |

```kdl
arg pwm_out kind=peripheral type=pwm rate=50 {                  // servo
arg timer kind=peripheral type=pwm rate=frequency {             // sch_timer
arg pwm kind=peripheral type=pwm rate=rate factor=1000 {        // dshot, rate in kbit/s
arg int kind=peripheral type=gpio edge=#true {                  // motion_mpu6000
```

- A module that sets a rate or waits for an edge states it. Without the
  property, a tool has nothing to compare and reports nothing.
- `rate` is the rate that the module asks for, and the drivers compare it as it
  is, not the closest rate that the timer has. Equal rates are necessary, not
  sufficient: a module can need a finer resolution than the first one has set
  up, and the timer may not have the rate at all.
- All `dshot_bidir` on one timer also need the same schedule. Only the
  documentation of the module says so.

## Quantities

A float or int value (a `link` or `const` argument, or an output) has a
quantity: `quantity="<expression>"`. A bool, a permit to arm and a heartbeat have none. Quantities exist
only in the descriptions and in the language of the host tooling; the
firmware checks structural types only.

A quantity is named by what it is, not by its unit. The firmware stores a
value in the unit of its quantity. The quantities and their units are listed
in [Units](module_descriptions.md#1-units) of the module reference.

### Unit of an angular velocity

`unit="Hz"` or `unit="rpm"` on a `float` with `quantity="angle/time"` names the
unit in which host tools show and take the value, such as the cut-off frequency
of a filter:

```kdl
arg cutoff kind=const type=float quantity="angle/time" unit="Hz" {
    doc "Cut-off frequency at -3 dB."
}
```

- The value stays in rad/s in the netlist, in the firmware and over NFCP, and so
  do `min`, `max` and `default`. 1 Hz is 2π rad/s, 1 rpm is 2π/60 rad/s.
- `unit` has no effect on the generated code, nor on which outputs fit an input.
- Without `unit`, tools show rad/s, as for the rotation of a gyro.
- `doc` of an item with a `unit` names no unit, since tools show it beside a value
  in Hz or rpm. A limit is given as a share of the rate of the schedule.
- The quantity is written as `angle/time`. A constant, a link and an output take
  a `unit`, also beside `size`.

### Units file

`src/module/units.nfunits` defines the quantities. The build validates every
module description against it and copies it with the descriptions to
`out/<target>/modules/` and `/int/modules/`.

```kdl
// Quantities of the module descriptions and their units, see docs/module_description_format.md
nodeflight-units version=1

unit time symbol="s" {
    doc "Time, in seconds."
}
```

| Node               | Arguments | Properties        | Children |
| ------------------ | --------- | ----------------- | -------- |
| `nodeflight-units` | none      | `version=1`       | none     |
| `unit`             | name      | `symbol`          | `doc`    |
| `doc`              | text      | none              | none     |

- `unit` takes the name of the quantity, a C identifier of more than one
  letter, unique in the file. `symbol` is the symbol of its unit, as `m/s²`.
- `doc` names what the quantity is and its unit, in one sentence.
- Entries are added when the first module needs them. The quantities are
  independent names: `acceleration` is not derived from `time`.

### Expressions

An expression is one or more factors joined by `*` or `/`, without spaces:

- a quantity of `units.nfunits`: `time`, `angle/time`;
- `1`, for a dimensionless value, as the only factor or the first one:
  `1`, `1/time` (a frequency in Hz);
- a variable, one lowercase letter: `x`, `x*time`, `x/y`.

A variable makes a module generic over quantities. `add_f` has `x` on its
inputs and on its output: the inputs have one quantity, and the output has
it too. `int_f` has `x` on its input and `x*time` on its output. Each instance
binds the variables anew.

Each variable of an output appears in an argument of the module, or is the
whole quantity of an output of the module, as `quantity="x"`. The order of the
outputs does not matter. A variable that no argument has is free: its value is
the quantity of what the output feeds. `sim_in_f` has the output `x`, so it
stands in for any sensor. The outputs of one module share a free variable, as
`x` and `x/time`. Any other variable is the error `Unbound variable <letter>`.

An actuator command, such as the value of a servo, is dimensionless,
`quantity="1"`, with the range −1 to 1.

Expressions contain `/`, which ends a bare word in KDL, so they are written
as quoted strings. The descriptions quote every quantity.

## Ranges and defaults

- `min=<number>` and `max=<number>` give the inclusive range of a float or
  int value, each optional. For an int value they are integers. `min` is at
  most `max`. For a `const` argument a tool rejects a word outside the range.
  For a `link` argument or an output, the range is the documented range of
  the values; the firmware does not check it.
- `default=<value>` on a normal `const` argument is the value a tool writes
  when the source of a configuration leaves the argument out. The firmware
  has no defaults: a `mod` line gives every word. The value has the type of
  the argument (`#true` or `#false` for bool) and lies within the range.
- An optional argument has no default: leaving it out writes `-`.

## Documentation

`doc` holds plain text: one or a few sentences, in present tense, on what
the item is or does, its unit where the quantity table does not say it, and
behaviour a configuration depends on (rates, start values, clamping, what
`-` does). Words in backquotes are code, as in Markdown.

## KDL subset

The build parses the descriptions with its own parser
(`builddef/lib/kdl.py`). It accepts the subset below, which is
valid KDL v2, and rejects anything outside it with an error that names the
construct.

- Nodes: a bare identifier as name, then arguments and properties separated
  by spaces or tabs, then an optional child block `{ ... }`. A node ends at
  a newline, `;`, `}` or the end of the file.
- Arguments and property values: quoted strings, bare identifiers (as
  strings), numbers, `#true` and `#false`.
- Properties: `key=value`, the key a bare identifier, each key once per
  node.
- Quoted strings on one line, with the escapes `\"`, `\\`, `\n` and `\t`.
- Numbers: decimal, with an optional sign, fraction and exponent: `1`,
  `-1.0`, `2.5e3`. A number with a fraction or an exponent is a float.
  Hexadecimal integers, with an optional sign: `0x08000000`.
- Comments: `//` to the end of the line.

Rejected: block comments `/* */`, slashdash `/-`, type annotations `(t)`,
raw strings `#"..."#`, multi-line strings `"""`, other escapes,
`#null`, `#inf`, `#nan`, octal and binary numbers, `_` in numbers, quoted property keys and node names, line continuations `\`.
Bare `true`, `false`, `null`, `inf` and `nan` are errors, as in KDL v2.

## Generated declarations

The language `moddesc` (`builddef/lib/moddesc/`) generates, for each
description `<file>.nfmod` of a target, two files in the object directory of
the target, at the path of `<file>.c` below it
(`build/<target>/nodeflight/src/module/math/arithmetic_md.c`):

- `<file>_md.c`: per module, its argument array, its output array and
  `const md_decl_t <file>_md_<module>`. A module without arguments or
  without outputs has NULL for the array.
- `<file>_md.h`: per module, `extern const md_decl_t <file>_md_<module>;`,
  the declarations of its init function and of the size of its storage, the
  index of each argument in `args[]`, and each `rate` of a `scheduler`
  argument as a float in Hz.

| Name           | Module named as its file (`sch_decim` in `sch_decim.nfmod`) | Other module (`add_f` in `arithmetic.nfmod`) |
| -------------- | ----------------------------------------------------------- | -------------------------------------------- |
| Declaration    | `sch_decim_md_sch_decim`                                    | `arithmetic_md_add_f`                        |
| Init function  | `sch_decim_init`                                            | `arithmetic_add_f_init`                      |
| Storage size   | `sch_decim_storage_size`                                    | `arithmetic_add_f_storage_size`              |
| Argument index | `SCH_DECIM_ARG_SCHEDULE_IN`                                 | `ARITHMETIC_ADD_F_ARG_IN`                    |
| Rate           | `FPORT_RATE_SCHEDULE`, in `fport.nfmod`                     | `<FILE>_<MODULE>_RATE_<ARG>`                 |

The init function is declared with the type `md_init_t` of
`src/core/module.h`. `<file>.c` defines it, not `static`, and includes
`<file>_md.h` relative to `src/` (`#include "module/math/arithmetic_md.h"`),
so the compiler checks its signature against the declaration. The words of
the description become C constants by the table of
[Kinds and structural types](#kinds-and-structural-types): `kind=link`
gives `MD_ARG_TYPE_LINK`, `type=float` gives `LK_TYPE_FLOAT`,
`optional=#true` gives `MD_ARG_MODE_OPTIONAL`, `list=0`
`MD_ARG_MODE_LIST` and `list=1` `MD_ARG_MODE_LIST_NONEMPTY`.

Per target, `module_index.c` and `module_index.h` in
`build/<target>/nodeflight/moddesc/` hold
`const md_decl_t *const module_index[]`, a pointer to the declaration of
every module of the target, sorted by module name, and its length
`module_index_count`. `module_index.h` also defines `MD_MAX_ARGS`, the most
arguments of a module type.
`src/core/module.c` looks up the module type of a `mod` line in it, and the
`CAP` class numbers the module types by their position in it.

## Build

The generator validates each description before it writes anything, and
fails the build with messages of the form

```
[moddesc error]: src/module/math/arithmetic.nfmod:12: Invalid type integer, expected one of float, bool, int
[moddesc error]: src/module/math/calculus.nfmod:4: Duplicate module add_f, also src/module/math/arithmetic.nfmod
```

A module type without its init function, or without its `MD_STORAGE()` or
`MD_NO_STORAGE()` line ([Init function](module_structure.md#init-function)),
fails the link; an init function whose signature differs from `md_init_t`
fails the compile of its C file.

Every generated file is an output of a build of ninja, with the description,
`units.nfunits` and the generator (`moddesc.py`, `kdl.py`) as inputs. The
generator writes a file only when its content changes, and its rules have
`restat`: a change of a description recompiles only what includes the
changed header, and a change of documentation, quantities, units or ranges
recompiles nothing.

The copies in `out/<target>/modules/` are written after the table of the
target, which validates every description of the target. After a failed
description the copies stay older than it, so the next build runs the
generators again.

### Registration

Each module registers its descriptions in its `.pbb`, merged with its
`lib.lang.c.mod`, so the gating of the module selects its descriptions too:

```
lib.merge [
    lib.lang.c.mod { src = ["${cwd}/arithmetic.c", "${cwd}/calculus.c",]; },
    lib.lang.moddesc.mod { dir = cwd; src = ["arithmetic.nfmod", "calculus.nfmod",]; },
]
```

`src/src.pbb` gives `inc = ["${cwd}",]` to `lib.lang.moddesc.mod`, so the
generated headers are included relative to `src/`.

### Module reference

The build copies the files of `docs/`, which `docs/docs.pbb` lists, to `out/docs/`. `builddef/lib/moddesc/moddoc.py` replaces marker lines in the copies:

| Marker | Place | Replacement |
| ------ | ----- | ----------- |
| `<!-- moddoc: units -->` | `module_descriptions.md`, once | Table of the quantities of `units.nfunits` |
| `<!-- moddoc: modules -->` | `module_descriptions.md`, once | List of all modules, by page |
| `<!-- moddoc: chapters <category> -->` | Any other page, once per category | One chapter per module |

- The category of a module is the directory of its description below `src/`, without `module/`.
- **A new category needs a marker on a page.** A new module in an existing category appears without a change of the documentation.
- The module types are those of the descriptions of every target, the union of `moddesc.src`.

The generator validates the descriptions as for the declarations, with the same errors. Its own errors:

```
[moddoc error]: docs: Missing marker <!-- moddoc: chapters math -->
[moddoc error]: docs/index.md:9: Duplicate marker <!-- moddoc: chapters math -->, also docs/modules/calculation.md:187
[moddoc error]: docs/new.md: Missing from the list of files of the documentation
```

A change of documentation regenerates the reference and recompiles
nothing.

### Tests

The tests of the parser, the generator and the module reference:

```
python3 builddef/lib/moddesc/moddesc_tests.py
python3 builddef/lib/moddesc/moddoc_tests.py
```

The unit test `src/core/test/module_test.c` checks that the table of the
target `test` is sorted by name.

## Adding a module

1. Write the description `<file>.nfmod` and the C file `<file>.c` beside it.
   The C file includes `<file>_md.h` and defines the init function of each
   module type, named as in [Generated declarations](#generated-declarations).
   It indexes `args[]` with the generated constants.
2. Register both in the `.pbb` of the module: the C file in
   `lib.lang.c.mod`, the description in `src` of `lib.lang.moddesc.mod`.
3. Run `./build.sh`.
