# Building blocks

An application is a graph of small functions. The firmware contains the functions, and the configuration selects and connects them. The complete signal path is therefore visible in one place, and each function is tested alone.

```mermaid
flowchart TB
  subgraph hw["Hardware access"]
    direction LR
    res["Resource<br/>pin, DMA stream"]
    per["Peripheral<br/>serial port, SPI, timer, pin"]
    res -- "claimed by" --> per
  end
  subgraph app["Application"]
    direction LR
    par["Parameter"] -- link --> m1
    m1["Module"] -- link --> m2["Module"]
    sch["Schedule"] -. runs .-> m1
    sch -. runs .-> m2
  end
  per -- "used by one module" --> m1
  classDef hwc fill:#fdf0e3,stroke:#d09a6a
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef sch fill:#eaf6ec,stroke:#7fb08a
  classDef data fill:#fff3c4,stroke:#b8962e
  class res,per hwc
  class m1,m2 mod
  class sch sch
  class par data
  style hw fill:#ffffff,stroke:#d09a6a
  style app fill:#ffffff,stroke:#7a9cc6
```

*Building block relations*

| Block | Role | Defined by |
| ----- | ---- | ---------- |
| Resource | Hardware with a single owner | Chip |
| Peripheral | Uniform access to one hardware function | Chip, with resources from the configuration |
| Module | One application function | Firmware, instantiated by the configuration |
| Link | Value path between modules | Configuration |
| Parameter | Named value that a host can change in operation | Configuration |
| Schedule | Execution time and priority for modules, see [Scheduling](scheduling.md) | Configuration |

## Resources

Two drivers on one pin or DMA stream disturb each other, often without a visible error. Single ownership turns this conflict into a load error:

- A peripheral claims its pins and DMA streams when a module takes it into use.
- A second claim stops the load, and the error names the resource.

Resources differ between CPU families. Some families have a separate DMA controller with streams to assign, others have DMA inside each peripheral.

## Peripherals

Chips implement the same function with different registers. A peripheral hides this difference, so a module runs unchanged on every CPU family that has the function.

The peripheral type follows the access method, not the connected device:

| Type | Typical use |
| ---- | ----------- |
| Serial | Byte streams: receiver, log, host connection. A USB port is also a serial peripheral |
| SPI | Transfers to sensors and memory cards |
| Timer | Pulse outputs, time base for schedules |
| Pin | Switches, indicators, chip select, interrupt input |

The configuration works in two steps, since a board description and an application often come from different authors:

```mermaid
flowchart LR
  t["Template<br/>peripheral and resources"] -- "named by a module" --> i["Interface<br/>hardware configured,<br/>resources claimed"] --> m["Module"]
  classDef data fill:#fff3c4,stroke:#b8962e
  classDef hwc fill:#fdf0e3,stroke:#d09a6a
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  class t data
  class i hwc
  class m mod
```

*Peripheral use. A template alone leaves the hardware untouched*

- Several templates can name the same pins, as alternatives for one board.
- An interface belongs to one module. A second module on the same peripheral stops the load.

## Modules

A module implements one function, such as a filter, a sum, a sensor or an output.

```mermaid
flowchart LR
  per["Peripheral"] -.-> mod
  par["Constants"] --> mod
  in["Inputs<br/>links"] --> mod["Module<br/>own memory,<br/>optional own task"]
  mod --> out["Outputs<br/>named values"]
  sch["Schedule"] -. runs .-> mod
  classDef hwc fill:#fdf0e3,stroke:#d09a6a
  classDef modc fill:#eaf1fa,stroke:#7a9cc6
  classDef schc fill:#eaf6ec,stroke:#7fb08a
  classDef data fill:#fff3c4,stroke:#b8962e
  class per hwc
  class mod modc
  class sch schc
  class in,out,par data
```

*Module interface. Not every module has all parts*

- **Instances.** One module type can have many instances, each with its own name and memory.
- **Outputs.** Other modules reach an output by instance name and output name.
- **Own task.** A module that waits for hardware has its own task, since waiting inside a schedule would delay all other modules there. Sensor drivers, receiver drivers, communication and storage work this way.

## Links

A link connects a module input to one output. The input reads the output memory directly, so a link adds no copy and no delay.

- **Type check.** Both ends have the same type. A mismatch stops the load.
- **Fan-out.** Any number of inputs can read one output. An input has one source.
- **Direction between stages.** A link leads to the same stage or to an earlier one, so a running [stage](startup.md#stages) never depends on one that failed to start.

[Data exchange between schedules](scheduling.md#data-exchange-between-schedules) describes links between tasks.

### Value types

Few types keep modules combinable. A physical unit is not part of the type: module descriptions hold it for host tools, and the firmware does not check it.

| Type | Content | Parameter possible |
| ---- | ------- | ------------------ |
| Float | Number, 32 bits | Yes |
| Int | Whole number, 32 bits | Yes |
| Bool | True or false | Yes |
| Vector | 2 to 16 floats from one module. The size is part of the type | No |
| Permit | Right to drive a dangerous output, see [Arming](arming.md) | No |
| Heartbeat | Sign that a schedule runs, see [Criteria from another schedule](arming.md#criteria-from-another-schedule) | No |

## Parameters

Controller gains need adjustment on the running system, without a new configuration. A parameter is a named value for this purpose. A module input reads it like an output.

- A host writes parameters in operation. The device checks type and range.
- A schedule reads the new value at its next access, also in the middle of a run.
- The device does not store changes. After a restart, each parameter has its value from the configuration.

## Example

A heating controller contains all blocks. The names describe functions, not actual module types:

```mermaid
flowchart LR
  spi["SPI peripheral"] -.-> temp
  subgraph s["Schedule, 10 Hz"]
    direction LR
    temp["Temperature<br/>sensor"] --> err["Difference"] --> ctl["Controller"] --> out["Heater<br/>output"]
  end
  set["Parameter<br/>set point"] --> err
  out -.-> tim["Timer peripheral"]
  classDef hwc fill:#fdf0e3,stroke:#d09a6a
  classDef modc fill:#eaf1fa,stroke:#7a9cc6
  classDef data fill:#fff3c4,stroke:#b8962e
  class spi,tim hwc
  class temp,err,ctl,out modc
  class set data
  style s fill:#eaf6ec,stroke:#7fb08a
```

*Heating controller. Solid: links. Dashed: peripheral access*
