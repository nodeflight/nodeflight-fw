# Modules

A configuration connects modules. This page lists all of them, by function. The build generates the tables and the chapters from the module descriptions (`.nfmod`) of the source tree, so they match the firmware. [Module description format](module_description_format.md) defines the source.

## Chapter layout

Each module has a chapter with its `mod` line, its arguments in the order of the line, and its outputs. A link names an output as `<instance>.<output>`.

| Argument takes | Word on the `mod` line |
| -------------- | ---------------------- |
| Peripheral | Tag of a `per` line for this peripheral type |
| Schedule | Name of a `sch` line. The module runs on this schedule |
| Schedule, driven | Name of a `sch` line. The module triggers this schedule |
| Link | Output of a module, or a parameter as `@<name>` |
| Constant | Number, `true` or `false` |
| Word | Any word, such as a name |

| Addition | Meaning |
| -------- | ------- |
| optional | `-` leaves the argument out |
| 1 or more | A list: the argument takes all remaining words |
| sampled | The input reads single samples of a possibly faster schedule |

The value types are described in [Value types](system/building_blocks.md#value-types). `float[3]` is a [vector](module_description_format.md#vectors) of three numbers. A default is a proposal for host tools: the line still needs the word.

## Module list

<!-- moddoc: modules -->

<a id="1-units"></a>
## Units

A value has a quantity, such as `time`, and each quantity has one unit. The firmware does not check quantities, host tools do.

<!-- moddoc: units -->

### Unit expressions

Expressions combine quantities with `*` and `/`:

| Expression | Meaning |
| ---------- | ------- |
| `time` | A quantity of the table: s |
| `angle/time` | A combination: rad/s |
| `1/time` | A frequency: Hz. An int has a resolution of 1 Hz |
| `1` | Dimensionless, such as an actuator command from -1 to 1 |
| `x`, `x*time` | Any quantity `x`, a single lowercase letter |

The arguments of a module bind its variables, separately for each instance:

| Module | Input | Output | Effect |
| ------ | ----- | ------ | ------ |
| `add_f` | `x` | `x` | All inputs and the output have the same quantity |
| `int_f` | `x` | `x*time` | The integral of a rate in rad/s is an angle |
| `sim_in_f` | None | `x` | The connected input decides the quantity |
