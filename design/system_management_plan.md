# System management plan

Changes of NodeFlight come from changed requirements. Each requirement is verified with evidence, so that three things are visible:

- **Change**: a change of behaviour shows as a changed requirement or as failed verification.
- **Capability**: a list of what the firmware does, with the evidence for each item.
- **Impact**: the parts, tests and limits that a change affects.

The plan claims no compliance with a standard and no safety level.

The plan covers the firmware. It does not cover a product that uses NodeFlight, such as a flight controller with its configuration and hardware.

## Breakdown

The breakdown has three levels: the system, seven subsystems, and components. A component is the lowest level, and a requirement on it is verified directly. It is a group of modules with one purpose, one driver, or one service, so that it is large enough for requirements of its own.

```mermaid
flowchart TB
  sys["<b>NodeFlight</b><br/>system"]
  mgt["<b>Management</b><br/>host access"]
  com["<b>Common targets</b><br/>device and protocol modules"]
  fun["<b>Fundamentals</b><br/>calculation modules"]
  sim["<b>Simulation</b><br/>model inputs and outputs"]
  plt["<b>Platform</b><br/>kernel"]
  lib["<b>Libraries</b><br/>functions inside modules"]
  tgt["<b>Targets</b><br/>chips and drivers"]
  sys --> mgt & com & fun & sim
  mgt & com & fun & sim --> plt & lib
  plt <--> tgt
  plt & tgt --> lib
  classDef top fill:#fff3c4,stroke:#b8962e
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class sys top
  class mgt,com,fun,sim mod
  class plt,lib,tgt base
```

*Arrows between subsystems: use of a service. All seven are parts of the system*

The Platform and the Targets use each other: the Platform starts the chip and its drivers, and a driver uses the configuration, the log and the kernel.

| Subsystem | Components | Border |
| --------- | ---------- | ------ |
| Platform | Start, configuration loader, links, schedules, memory, memory protection, faults, log, storage, parameters | Services that own a resource or a state of the system. Defines the interface that a target fulfils |
| Libraries | Arming permit, heartbeat, checksums, framing, hash | Functions that a module, a driver or the Platform calls. No resource, no schedule, no name in the configuration. Uses only time and atomic access of the Platform |
| Fundamentals | Mathematics, filters, arming, heartbeats, schedule division, time measurement | Modules that use only the Platform and Libraries. No peripheral |
| Common targets | One component per device or protocol: timers and pins, sensors, receivers, motor and servo outputs, SD card, serial log output | Modules that use a peripheral through its generic interface. No code for one chip |
| Management | NFCP, value streaming, recorder, common part of USB | Exchange of data with a host |
| Targets | [One component per chip family](#targets), and one for the common processor core | Start code, drivers, USB port. The only code that accesses chip registers |
| Simulation | Inputs, outputs and schedules of a simulation | Native target only |

A part belongs to the subsystem whose border it meets, independent of its directory. A module that meets two borders is divided. The build files follow the same separation: one file for each subsystem and component.

Requirements on third-party software belong to the subsystem that uses it, and are verified at its border. After an update of the software, the tests run again. Third-party software is therefore not part of Libraries.

Generators and build tools are outside the scope of this plan for now.

### Libraries

A module can delegate a requirement to a library. The requirement on the library states a property, and the analysis of the module relies on it.

As an example, a module that issues a permit relies on the property of the arming library that damaged or old memory is no valid permit. The module needs no evidence of its own for this property.

### Log and storage

The Platform has no output and no storage device. Both register from outside:

| Service | Interface of the Platform | Registered by |
| ------- | ------------------------- | ------------- |
| Log | Log output | Serial log output, NFCP, native target |
| Storage | File access: open, read, write, close, list | One file system for each disk, on a disk driver such as the SD card |

FatFs is the only file system, and stays in the Platform for now. The interface permits another one, such as a simple data structure for the internal disk.

### Targets

| Component | Content | Exceptions |
| --------- | ------- | ---------- |
| `cortex-m` | Fault entry, stack guard, linker script | `rp2350` has a linker script and a stack limit of its own |
| `stm32f` | STM32F4 and STM32F7: pins, SPI, serial port, timers, DMA, USB port | Clock setup, caches and memory regions, system timer, random numbers. Differences in registers inside the drivers |
| `nrf52` | nRF52840 | None |
| `rp2350` | RP2350 | None |
| `native` | Linux process | None |

A requirement on `stm32f` applies to both families. An exception is a requirement of its own that names the family or chip. A test on one family verifies the other one only with an analysis.

### Exceptions

The present code crosses the borders in the places below. The design of the system takes over this table, and each entry stays there until the code changes or the exception is accepted for good.

| Place | Difference from the structure |
| ----- | ----------------------------- |
| Native target starts the batch simulation | Targets use Simulation, on the native target only |
| USB ports of the chips include the interface of the common USB part | Targets use Management, until the Platform defines this interface |
| Stack size and priority of all tasks are in one table of the Platform | Platform knows modules of Common targets and Management, and the task of the Simulation |
| MPU-6x00 driver and the common part of USB call FreeRTOS directly | Common targets and Management use third-party software of the Platform without its interface |
| NFCP contains the class for the simulation | Management uses Simulation, on the native target only |
| Files are read and written through FatFs directly, by the configuration loader, NFCP and the recorder | No interface for file access. The disk driver interface exists, and the SD card registers to it, but it uses types of FatFs |
| String and map functions allocate memory | Libraries use the memory of the Platform |
| Heap includes the test header for failing allocations | Platform uses a part of the native target, in test builds only |

## Life cycle

```mermaid
flowchart LR
  need["Need or<br/>problem report"] --> req["Requirements"]
  req --> des["System design<br/>with use cases"]
  des -->|"requirements on<br/>the next level"| req
  des --> imp["Implementation"]
  imp --> ver["Verification"]
  req -->|"method and<br/>pass criteria"| ver
  ver --> rep["Verification<br/>report"]
  ver -->|"finding"| need
  classDef spec fill:#fff3c4,stroke:#b8962e
  classDef work fill:#eaf1fa,stroke:#7a9cc6
  classDef done fill:#eaf6ec,stroke:#7fb08a
  class need,req,des spec
  class imp,ver work
  class rep done
```

*Life cycle of a change*

| Step | Complete when |
| ---- | ------------- |
| Requirements | Each has a source, a verification method and an approval |
| System design | Each requirement of the level is met by the design, each use case serves a requirement, and each part has requirements with a reference to the design |
| Implementation | The code meets its requirements, and the change names them |
| Verification | Each affected requirement has current evidence, or is listed as open |
| Verification report | It shows the state of each requirement for one commit |

Existing code enters the life cycle at the requirements, from the top level downwards. They come from the needs of the maintainer, users and integrators, not from the code: a description of the code cannot reveal a defect in it.

The requirements of a topic arise in rounds:

1. The maintainer names the topic and its needs in a few words.
2. The author returns a draft of three to seven requirements, with the differences from the code and at most three questions.
3. The maintainer corrects the draft. The next round starts from the correction.

A difference between requirement and code has two solutions: the requirement changes, or the code does. The code can also change to permit a simpler requirement.

## System design

The system and each subsystem have a design with three parts:

| Part | Content |
| ---- | ------- |
| Use cases | Actor, goal and conditions, with the requirements of the same level that the use case serves |
| System model | Diagram of the signal paths across the border and between the parts |
| Breakdown | List of the parts, with the requirements on each |

A use case shows how the level meets its requirements. A use case that serves no requirement is not needed, or a requirement is missing.

Some properties arise only from several parts together, such as latency, processor load and memory use. They stay requirements of the level where they arise, with a budget for each part, and are verified at that level.

## Requirements

### Sources

| Kind | Source | Additional content |
| ---- | ------ | ------------------ |
| Top level | Need of a user or an integrator, or a problem report | The need |
| Allocated | Requirement of the level above, divided by its system design | Link to the design decision that divides it |
| Derived | Decision in the system design of the level above, such as the use of a chip or a buffer | Link to the section of the design, and [effect on the level above](#derived-requirements) |
| Assumption | Condition that NodeFlight cannot fulfil itself, such as a supply voltage or a connected monitor | The party that fulfils it |

A requirement without a source is not needed, or a requirement or a design decision above it is missing.

### Writing

- One behaviour per requirement, with "shall".
- Externally visible behaviour of the part, not its implementation.
- Numbers with unit, tolerance and conditions. No "fast", "robust" or "if possible".
- Reaction to invalid input and to failure, stated as separate requirements.
- One verification method that can fail.

| Unsuitable | Suitable |
| ---------- | -------- |
| The monitor detects a stopped schedule quickly. | The monitor shall report a heartbeat as unhealthy at its first run after the age of the heartbeat exceeds the configured limit. |

### Derived requirements

A derived requirement adds behaviour that the level above did not ask for in these words. It exists because of a design decision, and the reference can be loose. When the decision goes away, the requirement goes with it.

As an example, a defect of the SPI peripheral needs a requirement only while a design uses SPI, such as for storage on an SD card:

```mermaid
flowchart LR
  a["Requirement<br/>storage of<br/>a configuration"] --> b["System design<br/>SD card over SPI"]
  b --> c["Requirement on the<br/>SPI driver, with the<br/>chip defect as reason"]
  classDef spec fill:#fff3c4,stroke:#b8962e
  classDef des fill:#eaf1fa,stroke:#7a9cc6
  class a,c spec
  class b des
```

*Origin of a derived requirement*

A new derived requirement answers two questions:

1. Does it change a behaviour that the level above depends on? If so, the requirement above changes as well.
2. Does it change the reaction to a fault, or a limit of a monitor? If so, the [safety concept](../docs/system/safety.md) is updated in the same change.

### Incomplete requirements

A requirement can exist before the design that fulfils it. The trace then stays incomplete and shows the gap.

As an example, a requirement asks the servo driver for a safe state, and the design of the driver has to define it:

| Design of the driver | Result |
| -------------------- | ------ |
| "The servo keeps its last position when its schedule stops" | The trace is complete |
| Nothing about a stopped schedule | The trace is incomplete, also when the code has a defined behaviour |

### Identification

Each requirement has an identifier that is unique in the whole project, including its subprojects. It stays the same when the text, the chapter or the parent changes, and is never used again after a removal. A requirement that moves to another part gets a new one. A link points from the lower level to the upper level. The opposite direction is computed.

### Change

```mermaid
flowchart LR
  a["Change of a<br/>requirement"] --> b["Linked requirements,<br/>analyses and tests<br/>become outdated"]
  b --> c["Check of<br/>each outdated item"]
  c -->|"still valid"| d["Confirmed"]
  c -->|"not valid"| e["Changed"]
  e --> b
  classDef chg fill:#fdf0e3,stroke:#d09a6a
  classDef ok fill:#eaf6ec,stroke:#7fb08a
  class a,b,c,e chg
  class d ok
```

*Effect of a changed requirement*

A change starts at the requirement. A change of code without a changed requirement keeps the behaviour, such as a restructuring, or corrects a difference from an existing requirement.

A requirement, its implementation and its verification change together. The difference between two commits, such as two releases, lists added, changed and removed requirements. With the measured processor load and memory use of both, it shows the impact of an upgrade.

## Safety

Safety is a property of the complete product. NodeFlight permits unsafe configurations, so "motors off after a fault" is a requirement of the product, not of NodeFlight. The requirements on NodeFlight are of three kinds:

| Kind | Example of the subject |
| ---- | ---------------------- |
| A safe product is possible | Permit input of a motor output, halt state of an output |
| A configuration is open to evaluation | Monitors are explicit, and a connection is visible in the configuration |
| A monitor is trustworthy | Detection time, faults it detects, faults it does not detect, independence from the monitored part |

The first requirements, in the words of the maintainer:

- All drivers should in case of failures enter a predefined safe state.
- All hazardous drivers and outputs should be controlled by a validated permit to run.
- All permits to run hazardous drivers must come from a source with multi-step safety mechanism to reduce risk of accidental trigger.

Together they let an integrator build "motors off" as the safe state of a multicopter.

The third requirement has an exception: a module of the class `dangerous` can issue a permit without a sequence, and gives a warning. It serves test beds, and devices with motors but without propellers.

An output is hazardous when it is made for a device that can injure a person or damage property by an unintended action, such as a motor for propulsion. It has a permit input. Today this is the motor output `dshot`.

Servo and pin outputs are not hazardous in this sense, since a servo normally moves a rudder. An integrator who connects a hazardous device to one of them selects its input by the permit, in the same schedule.

A trustworthy monitor also needs requirements on the Platform: a monitor is only independent when a fault in another part cannot change its data or stop its schedule. Limits that remain are assumptions for the product.

## Verification

### Methods

| Method | Use | Evidence |
| ------ | --- | -------- |
| Test | Default for behaviour | Result of a test case that names the requirement |
| Analysis | Behaviour that a test cannot cover, such as a worst case, or a requirement met by several parts | Written argument, see [Analysis](#analysis) |
| Inspection | Property of a text or a structure, such as a documented limit | None stored. The requirement stays open |

Tests are written from the requirement, not from the code. They cover the valid range with its limits, and invalid input and failures.

### Environments

| Environment | Proves | Does not prove |
| ----------- | ------ | -------------- |
| Unit test on a computer | Calculation, state logic, error handling | Timing, compiler and processor of the target |
| Simulation | Interaction of modules in model time | Execution time, peripherals |
| Target board | Drivers, timing, memory protection, start | Chips that were not tested |

The separation of the target code decides where a requirement is verified:

| Requirement on | Applies to | Verified |
| -------------- | ---------- | -------- |
| Module without target code | The code, independent of target and build | On a computer, once for all targets |
| Target code | One chip family, or the families that share the code | On a target board |
| System | A build on a target | On a target board or in the simulation |

The difference between code and build, such as compiler and processor, is therefore covered only by the tests of the system. A result of target code applies to another chip family only with an analysis.

### Evidence from a board

A board test does not run in each build. Its result is no part of the repository, and counts only for the commit that the board ran.

### Analysis

An analysis contains enough detail for another person to repeat it with the same result:

1. Requirement and conclusion
2. Requirements of the parts that the argument uses
3. Assumptions, with their owners
4. Rationale: why the requirements of the parts, together with the design, fulfil the requirement
5. Limits: what the analysis does not cover
6. Test of the combined parts, or the reason for its absence

A link to the requirements of the parts is not an analysis. If one of them is open, the conclusion is open.

### Completeness

| Finding | Meaning |
| ------- | ------- |
| Requirement without a design that fulfils it | Incomplete trace |
| Requirement without evidence | Open verification |
| Use case without a requirement | Missing requirement, or unnecessary use case |
| Test without a requirement | Missing requirement, or unnecessary test |
| Code that no requirement-based test executes | Missing test, missing requirement, unnecessary code, or code for another configuration or target |
| Link to an unknown identifier | Error |

### Report

Each build with tests creates a verification report for the system and for each subsystem. The state of a requirement is computed from links and evidence, never written by hand. The first matching state applies:

| State | Condition |
| ----- | --------- |
| Verified | Current evidence, passed |
| Failed | Current evidence, failed |
| Outdated | Evidence for an old revision of the requirement |
| Open | No evidence |

A gap in the design is no state: the design does not define how the requirement is fulfilled, or has an open point. The report shows it beside the state, so a verified requirement with a gap is not finished.

The report also shows measured processor load and memory use beside their budgets.

A link error or a failed test stops the build. Gaps in the design, and open and outdated items do not stop it. They are accepted by name for a release.

## Roles

| Role | Task |
| ---- | ---- |
| Author | Writes requirements, design, code and tests |
| Tester | Performs board tests |
| Maintainer | Corrects and approves requirements, accepts open items and releases |

The plan requires traceability, not independence between the roles.

## Configuration management

Requirements, designs, analyses and code are in one repository, so that a commit identifies a consistent set. A release is a commit with its verification report. Problem reports are in the issue tracker, and refer to the requirement by its identifier.

## Increments

The documents in `design/` stay on one branch until all increments are complete. The approval of an increment starts the next one without a merge.

| Increment | Result | Complete when |
| --------- | ------ | ------------- |
| 1. Plan | This document | Process and breakdown are approved |
| 2. Structure | [Format](format.md) of requirements and designs | An example of each kind of item fits the format |
| 3. Top level | Requirements on the system, each with its verification method as a mock-up. No design, tests or results | The maintainer accepts the level of detail |
| 4. Requirements | System design, then the requirements of one subsystem per review. A check of the blocks and links | Each known need has a requirement, each use case serves one, and each part has requirements |
| 5. Verification | Existing tests linked, gaps listed, verification report from the build | Each requirement has a state, and open items are accepted or have an issue |

When the process and the structure of the subsystems are agreed, code can be restructured on the main branch. Each restructuring is a task of its own, and permits a cleaner set of requirements.

Development continues on the main branch in the meantime. The branch follows it at the start of each increment, and changed behaviour is compared with the requirements written so far.

## Open points

### Detail of the links in a design

Each design decision names the requirements that it meets. The maintainer approved this form as a trial, and doubts that such specific links last in the long run (nodeflight-fw#9m1e).

In their view, the design is more of an instruction that provides outgoing requirements. The verification plan then explains why the analysis and the tests cover the requirements. The links would only say which chapters correspond to which requirements.

This would change with links from a chapter instead of a decision:

| Item | Today | With links per chapter |
| ---- | ----- | ---------------------- |
| `meets` | At each decision | Once per chapter of the design |
| Source of a requirement on a part | A decision | A chapter |
| Decisions | Items with an identifier and a revision | Text of the chapter, without identifiers |
| Revision | Of each decision | Of the chapter, so a change makes more links outdated |
| Reason why the parts fulfil a requirement | Seen from the decisions | Written in the verification plan, by the analysis |
| Gap in the design | The tool finds a requirement without a decision | The tool finds a requirement without a chapter. A reviewer finds the rest |

The form stays as it is until the maintainer decides. No finer links and no further kinds of items are added.

## Format

Requirements and designs are Markdown files in `design/` with blocks of KDL. The text holds explanations and reasons, and a tool checks the blocks. [Format](format.md) defines the files, the blocks and the identifiers.
