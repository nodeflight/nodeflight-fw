# NodeFlight module descriptions

Each module C file has a description file beside it: `arithmetic.kdl`
describes the module types `add_f`, `sub_f`, `mul_f`, `div_f` and `neg_f` of
`arithmetic.c`. A description gives the module, its arguments and its
outputs: names, kinds, structural types, quantities, ranges, defaults and
documentation. Host tooling reads them: a catalog of modules, a compiler of
configurations, a language server that shows argument names beside the
positional words of a `mod` line.

The firmware does not contain the descriptions. `MD_DECL` in the C source
stays the definition that the firmware uses, and the build checks each
description against it (see [Build check](#build-check)). The build copies
the descriptions of the modules a target contains to `out/<target>/modules/`
and to `/int/modules/` of each deployment of that target. The NFCP
capability class (`CAP`) reports what the firmware contains;
`/int/modules/` is a separate copy and can differ from it.

## File layout

A description file is UTF-8 text in a subset of [KDL v2](https://kdl.dev)
(see [KDL subset](#kdl-subset)). The first node names the format and its
version. Each further node describes one module type of the C file of the
same name.

```kdl
// Module descriptions of calculus.c, see docs/module_descriptions.md
nodeflight-modules version=1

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

A file describes every module type its C file declares with `MD_DECL`, and
no other. The file name without `.kdl` is unique across the source tree: the
copies in `modules/` are flat.

## Nodes

| Node                 | Arguments   | Properties       | Children                    |
| -------------------- | ----------- | ---------------- | --------------------------- |
| `nodeflight-modules` | none        | `version=1`      | none                        |
| `module`             | name        | none             | `doc`, then `arg`s, then `output`s |
| `arg`                | name        | by kind, below   | `doc`                       |
| `output`             | name        | `type`, `quantity`, `min`, `max` | `doc`       |
| `doc`                | text        | none             | none                        |

- `nodeflight-modules` is the first node of the file, once.
- `module` takes the module type name of `MD_DECL`: the second word of a
  `mod` line.
- `arg` nodes are in the order of `MD_ARG_DECL`, which is the positional
  order of the words after the module type on a `mod` line.
- `output` nodes are in the order of `MD_OUTPUT_DECL`. A link names an output
  `<instance>.<name>`.
- Names of modules, arguments and outputs are C identifiers. The names of
  the arguments and of the outputs of a module are unique within it.
- Every `module`, `arg` and `output` has exactly one `doc`.

## Kinds and structural types

The kind of an argument is the kind of word a `mod` line gives for it. The
structural type is what the firmware checks for that word: `MD_ARG_TYPE_*`
and the subtype of `MD_ARG_DECL`.

| `kind=`      | Word of the `mod` line         | Structural type            | `MD_ARG_TYPE_*` and subtype     |
| ------------ | ------------------------------ | -------------------------- | ------------------------------- |
| `peripheral` | tag of a `per` line            | `type=any\|gpio\|serial\|pwm\|spi` | `PERIPHERAL`, `PP_NONE`, `PP_GPIO`, ... |
| `scheduler`  | name of a `sch` line           | `dir=in\|out`              | `SCHEDULER`, `SC_DIR_IN`, `SC_DIR_OUT` |
| `link`       | `<instance>.<output>`, `@<var>` | `type=float\|bool\|int`   | `LINK`, `LK_TYPE_*`             |
| `const`      | number, `true` or `false`      | `type=float\|bool\|int`    | `CONST`, `LK_TYPE_*`            |
| `string`     | any word                       | none                       | `STRING`                        |

- `scheduler dir=in`: the module runs on each run of the schedule (it
  registers as a client). `dir=out`: the module is the source of the
  schedule; it sets the nominal period and triggers the runs. A schedule has
  one source.
- `type=any` of a peripheral accepts a peripheral of every type.
- `optional=#true` on an `arg` makes it optional (`MD_ARG_MODE_OPTIONAL`): the
  `mod` line may give `-` to leave it out. Without it the argument is normal.
- An output has the structural type of a link (`type=float|bool|int`).

| Kind         | Properties of `arg`                                                  |
| ------------ | -------------------------------------------------------------------- |
| `peripheral` | `kind`, `type`, `optional`                                           |
| `scheduler`  | `kind`, `dir`, `optional`                                            |
| `link`       | `kind`, `type`, `quantity`, `min`, `max`, `optional`                 |
| `const`      | `kind`, `type`, `quantity`, `min`, `max`, `default`, `optional`      |
| `string`     | `kind`, `optional`                                                   |

`kind`, `type` and `dir` are required where listed. Any other property is an
error.

## Quantities

A float or int value (a `link` or `const` argument, or an output) has a
quantity: `quantity="<expression>"`. A bool value has none. Quantities exist
only in the descriptions and in the language of the host tooling; the
firmware checks structural types only.

A quantity is named by what it is, not by its unit. The unit in the table is
the unit of the value in the firmware.

| Quantity       | Unit                               | Used by                  |
| -------------- | ---------------------------------- | ------------------------ |
| `time`         | s                                  | `int_f`, frequencies     |
| `temperature`  | °C                                 | none yet                 |
| `angle`        | rad                                | `motion_mpu6500`         |
| `acceleration` | g, standard gravity, 9.80665 m/s²  | `motion_mpu6500`         |

Entries are added when the first module needs them. The quantities are
independent names: `acceleration` is not derived from `time`.

An expression is one or more factors joined by `*` or `/`, without spaces:

- a quantity of the table: `time`, `angle/time`;
- `1`, for a dimensionless value, as the only factor or the first one:
  `1`, `1/time` (a frequency in Hz);
- a variable, one lowercase letter: `x`, `x*time`, `x/y`.

A variable makes a module generic over quantities. `add_f` has `x` on both
inputs and on its output: the inputs have one quantity, and the output has
it too. `int_f` has `x` on its input and `x*time` on its output. Each
variable of an output appears in an argument of the module. Each instance
binds the variables anew.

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
(`builddef/lib/moddesc/moddesc.py`). It accepts the subset below, which is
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
- Comments: `//` to the end of the line.

Rejected: block comments `/* */`, slashdash `/-`, type annotations `(t)`,
raw strings `#"..."#`, multi-line strings `"""`, other escapes,
`#null`, `#inf`, `#nan`, hexadecimal, octal and binary numbers, `_` in
numbers, quoted property keys and node names, line continuations `\`.
Bare `true`, `false`, `null`, `inf` and `nan` are errors, as in KDL v2.

## Build check

The language `moddesc` (`builddef/lib/moddesc/`) checks the descriptions of
each target and copies them to `out/<target>/modules/`. The default build
(`./build.sh`) runs it for every target; the image of each deployment
depends on the copies. The check fails the build with messages of the form

```
[moddesc error]: src/module/math/arithmetic.kdl:12: add_f arg 3 in_2: type int, MD_DECL float
[moddesc error]: src/module/math/calculus.kdl:4: int_f: output count 2, MD_DECL 1
[moddesc error]: src/module/math/calculus.c: Missing description calculus.kdl
```

### Declarations from the native build

`nodeflight --modules`, the program of the native target, prints its module
declarations and exits before the RTOS starts (`src/platform/native/module_list.c`).
One line per item, fields separated by one space:

```
module <name>
arg <name> <mode> <kind> <type>
output <name> <type>
```

The lines of a module follow its `module` line: arguments, then outputs,
each in declaration order. `<mode>` is `normal` or `optional`. `<kind>` and
`<type>` are the words of the description format: the `type` of a
peripheral, link or const, the `dir` of a scheduler, `-` for a string.

The check compares, for each module of the description with the
declaration of the same name:

- the module name;
- the argument count, and per argument in order: name, mode, kind and
  structural type;
- the output count, and per output in order: name and structural type.

Documentation, quantities, ranges and defaults are not compared.

### Registration and pairing

Each module registers its descriptions in its `.pbb`, merged with its
`lib.lang.c.mod`, so the gating of the module selects its descriptions too:

```
lib.merge [
    lib.lang.c.mod { src = ["${cwd}/arithmetic.c", "${cwd}/calculus.c",]; },
    lib.lang.moddesc.mod { dir = cwd; src = ["arithmetic.kdl", "calculus.kdl",]; },
]
```

`src` lists descriptions that are compared with the native declarations.
`unchecked` lists descriptions of modules that the native target does not
build, so `nodeflight --modules` cannot print them. They are parsed and
validated, and paired with their C file, but not compared. The `.pbb` that
lists one says why.

| Unchecked | Why                                                          |
| --------- | ------------------------------------------------------------ |
| `usb_msc` | `src/usb/` builds for the STM32F7 chips only; native has no USB port |

For each target the check also pairs C files and descriptions. It finds the
module names of `MD_DECL` lines in the C sources of the target, by name only.
The build fails when:

- a C file with `MD_DECL` has no registered description beside it;
- a description lacks a module of its C file, or describes a module its C
  file does not declare;
- a description has no C file of the same name in the build of the target;
- a module in `src` is missing from the native declarations, or a module in
  `unchecked` is present in them;
- on the native target, a declaration has no `MD_DECL` line in the sources.

The copies are written only when every check passes. After a failed check
the copies stay older than the changed input, so the next build runs the
check again.

The tests of the parser and the check:

```
python3 builddef/lib/moddesc/moddesc_tests.py
```

## Adding a module

1. Write the C file with `MD_DECL`, and its description `<file>.kdl` beside
   it.
2. Register both in the `.pbb` of the module: the C file in
   `lib.lang.c.mod`, the description in `src` of `lib.lang.moddesc.mod`, or
   in `unchecked` with the reason if the native target does not build it.
3. Run `./build.sh`. A mismatch with `MD_DECL` fails the build.
