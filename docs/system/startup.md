# Configuration and start

Control applications differ in structure, not only in numbers. Text files therefore define the complete application: modules, links, schedules and hardware use. One firmware image serves many applications, and an application change needs no compiler.

```mermaid
flowchart LR
  subgraph dev["Device"]
    direction LR
    fw["Firmware<br/>module types, drivers"] --> sys["Running system"]
    int["Internal disk<br/>board configuration"] --> sys
  end
  ext["Memory card<br/>application configuration"] --> sys
  classDef a fill:#eaf1fa,stroke:#7a9cc6
  classDef b fill:#fdf0e3,stroke:#d09a6a
  classDef c fill:#eaf6ec,stroke:#7fb08a
  class fw a
  class int,ext b
  class sys c
  style dev fill:#ffffff,stroke:#555555
```

*System parts. A small application can also be on the internal disk alone*

## Netlist

The device reads a **netlist**: a text file with one instruction per line. The simple format keeps the loader small, and a person can read a problem line without a tool. Host tools generate netlists from node diagrams.

| Instruction | Effect |
| ----------- | ------ |
| Stage begin and end | Encloses lines that start together |
| Peripheral | Stores a hardware template |
| Schedule | Creates a schedule |
| Parameter | Creates a named value |
| Module | Creates a module instance with its constants and links |
| Include | Adds another netlist to the load queue |

[Configuration files](../configuration.md#configuration-files) describes the syntax.

## Board and application split

A board has one developer, but many applications. Two storage places separate their work:

| Part | Storage | Author | Content |
| ---- | ------- | ------ | ------- |
| Board configuration | Internal disk, written with the firmware | Board developer | Host connection, log, memory card, templates for hardware on the board |
| Application configuration | Memory card, or another writable disk | Application developer | Control functions, and hardware wired to the board |

A [deployment](../deployments.md) combines the firmware for one chip with one board configuration. The device cannot write its internal disk, so a wrong application file cannot change it.

## Boot sequence

```mermaid
flowchart TB
  r["Reset"] --> k["Clock, kernel, log"]
  k --> i["Internal disk"]
  i --> b["Board configuration<br/>stage by stage"]
  b --> c["Memory card<br/>available"]
  c --> a["Application configuration<br/>stage by stage"]
  a --> d["Load complete:<br/>identity and status in the log"]
  classDef fwc fill:#eaf1fa,stroke:#7a9cc6
  classDef cfg fill:#fdf0e3,stroke:#d09a6a
  classDef ok fill:#eaf6ec,stroke:#7fb08a
  class r,k,i fwc
  class b,c,a cfg
  class d ok
```

*Boot sequence. The board configuration opens the card and includes the application*

The load runs below all schedules. A stage that has started therefore runs with full timing while later stages still load.

## Stages

An error in a less important function must not prevent the essential functions from starting. A **stage** sets this boundary: its lines start as one unit, in file order.

```mermaid
flowchart LR
  a["Stage 1<br/>host access, log"] -- started --> b["Stage 2<br/>control"] -- "error" --> c["Stage 3<br/>navigation"]
  classDef ok fill:#eaf6ec,stroke:#7fb08a
  classDef bad fill:#fbe3e3,stroke:#c06060
  class a,b ok
  class c bad
```

*Error in stage 3: stages 1 and 2 continue*

- **Creation.** Each line takes effect at once. A module with its own task, such as a log or a memory card, works before the stage end.
- **Start.** Links, module calculation and schedules start at the stage end.
- **Failure.** The first failed stage ends the load. Its schedules never run, but tasks that its modules created continue.
- **Order.** Essential functions come first. Host access belongs in the first stage, so a wrong application file can be replaced.
- **Version.** Each stage names the firmware version that it is written for. An incompatible version is an error.

Stages limit configuration errors only. A software fault stops the complete firmware, see [Safety concept](safety.md).

## Load errors

A partly working application is hard to recognize from outside. Every error therefore ends the load, and the device reports the exact place:

| Load state | Meaning | Running functions |
| ---------- | ------- | ----------------- |
| Complete | All stages started | All |
| Degraded | Error after at least one started stage | Schedules of started stages |
| Stopped | Error before the first stage end | No schedule |

An error report contains file, line and reason, such as an unknown module type, a busy resource or an unknown link. It goes to the log, and a host can read it later. Exhausted memory during the load is an error of the same kind.

[Errors](../configuration.md#errors) lists the messages.

## Identity

A fault report is useful only with the exact software and configuration. The device therefore calculates its identity from the content, not from a version number that someone has to update:

| Identity | Covers | Changes with |
| -------- | ------ | ------------ |
| Build ID | Firmware image | Any code change |
| Configuration digest | All executed netlist lines | Any configuration change, except comments and spacing |
| Parameter digest | Present parameter values | Any changed value |

A host calculates the same configuration digest from its own files. Equal digests prove that the device runs these files. [Device identity and load status](../identity.md) defines the calculation.
