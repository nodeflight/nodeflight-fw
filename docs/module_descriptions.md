# NodeFlight modules

The module types of the firmware, and the units of their values. The build
generates the tables from the module descriptions (`.nfmod`) of the source
tree into `out/docs/module_descriptions.md`; in `docs/module_descriptions.md`
they are markers. The format of the descriptions is in
[Module description format](module_description_format.md).

## 1. Units

A value of a module, an argument or an output, has a quantity, named by
what it is: `time`, not seconds. The firmware stores a float value in the
unit of its quantity, as given in the table. `src/module/units.nfunits` defines
the quantities.

<!-- moddoc: units -->

### Unit expressions

The unit of a value is an expression: factors joined by `*` and `/`, without
spaces.

| Expression    | Unit                                                         |
| ------------- | ------------------------------------------------------------ |
| `time`        | A quantity of the table: s                                   |
| `angle/time`  | A combination of quantities: rad/s                           |
| `1/time`      | A frequency: Hz                                              |
| `1`           | Dimensionless; an actuator command, as of a servo, in −1..1  |
| `x`, `x*time` | Generic, with the variable `x`                               |

A variable is one lowercase letter. Each module instance binds its variables
anew, from the values of its arguments. A variable of an output that is in no
argument is free: it is the quantity of what the output feeds.

- `add_f` has `x` on its inputs and on its output: all inputs have one
  quantity, and the output has it too.
- `int_f` has `x` on its input and `x*time` on its output: the integral of
  an `angle/time` is an `angle`.
- `sim_in_f` has `x` on its output only: it stands in for a sensor of any
  quantity.

### Integer values

An int value counts whole units of its expression: an int `1/time` is a
frequency in Hz with a resolution of 1 Hz. No value has a scaled fixed-point
representation.

## 2. Modules

The modules are grouped by category: the directory of the description below
`src/`, without `module/`. Each module has a table of its arguments, in the
order of the words after the module type on a `mod` line, and a table of its
outputs, named `<instance>.<output>` by a link.

| Column      | Content                                                                 |
| ----------- | ----------------------------------------------------------------------- |
| `#`         | Position of the word after the module type on the `mod` line, from 1    |
| Kind        | `peripheral`, `scheduler`, `link`, `const` or `string`, see [Kinds and structural types](module_description_format.md#kinds-and-structural-types); for `scheduler` the direction `dir=in` (runs on the schedule) or `dir=out` (source of the schedule), with its nominal rate if the module fixes it; `downsample`: the input is meant to read single samples of a faster source; optional: the word may be `-`; list: the argument takes all remaining words |
| Type        | Peripheral type of a `peripheral`; `float`, `bool`, `int`, `arming` (a permit to arm) or `heartbeat` (a sign that a schedule runs) of a value; `float[<n>]` for a [vector](module_description_format.md#vectors) of `<n>` numbers |
| Unit        | Unit expression of a float or int value, see [Units](#1-units)          |
| Range       | Inclusive range of the value                                            |
| Default     | Value that a tool writes when a configuration leaves the argument out   |

<!-- moddoc: modules -->
