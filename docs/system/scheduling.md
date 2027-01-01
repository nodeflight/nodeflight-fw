# Scheduling

A control system combines functions with different time demands: fast control loops, slower outer loops, and communication without a deadline. Schedules give each group its own rate and priority, so one group cannot disturb a more urgent one.

A **schedule** is a FreeRTOS task that runs a list of modules, one after the other, each time its **source** triggers it. The configuration defines all schedules. The firmware has no fixed control loop.

```mermaid
flowchart LR
  src["Source<br/>timer, sensor, receiver,<br/>other schedule"]
  subgraph sch["Schedule: one task"]
    direction LR
    m1["Module 1"] --> m2["Module 2"] --> m3["Module 3"] --> tap["Taps<br/>value sampling"]
  end
  src -- trigger --> m1
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef out fill:#eeeeee,stroke:#555555
  class src hw
  class m1,m2,m3 mod
  class tap out
  style sch fill:#eaf6ec,stroke:#7fb08a
```

*Schedule execution pipeline*

## Schedule evaluation

A fixed order makes the signal delay predictable. Each run therefore has the same steps:

1. The task waits for a trigger.
2. Each module runs once, in configuration order.
3. The recorders check their start condition, and the taps run. They sample values for a host or a recording, after all modules, so a sample holds values from one complete run.
4. The timing figures are updated.
5. The schedules that follow this one are triggered.

A module reads its inputs directly from other modules. The configuration order decides the value age:

```mermaid
flowchart LR
  subgraph run1["Run n"]
    direction LR
    a1["difference"] --> b1["controller"] --> c1["filter"]
  end
  subgraph run2["Run n + 1"]
    direction LR
    a2["difference"] --> b2["controller"] --> c2["filter"]
  end
  c1 -. "feedback:<br/>one run old" .-> a2
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  class a1,b1,c1,a2,b2,c2 mod
  style run1 fill:#eaf6ec,stroke:#7fb08a
  style run2 fill:#eaf6ec,stroke:#7fb08a
```

*Value age within one schedule*

- An input from an **earlier** module has its value from the same run.
- An input from a **later** module has its value from the previous run. Every feedback loop contains one such link.

## Trigger sources

A control loop reacts fastest when it starts as soon as new data exists. A schedule can therefore follow a data source instead of a clock:

| Source class | Trigger | Use |
| ------------ | ------- | --- |
| Hardware timer | Fixed rate, by interrupt | Functions without a data source |
| Sensor driver | Each valid sample | Control with minimum delay from the measurement |
| Receiver driver | Each received frame, and a slow rate during signal loss | Command input |
| Other schedule | Every n-th run | Slower loops in step with a fast one |
| Simulated time | Simulation clock | Tests on a computer |

Each schedule has exactly one source. The source also sets the **nominal period**, which filters and integrators use in their calculation. They do not use the measured period. A schedule that follows another one has the nominal period of that one times n. The load stops at a schedule without a source, and at one that follows itself, directly or through others.

```mermaid
flowchart TB
  int["Sensor interrupt<br/>8 kHz"] --> gyro["Sensor driver task"]
  gyro -- "each sample" --> imu["Fast schedule<br/>8 kHz"]
  imu -- "every 4th run" --> control["Control schedule<br/>2 kHz"]
  uart["Serial port"] --> rx["Receiver driver task"]
  rx -- "each frame" --> radio["Command schedule<br/>250 Hz"]
  radio -. "values" .-> control
  imu -. "values" .-> control
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  classDef task fill:#fff3c4,stroke:#b8962e
  classDef sch fill:#eaf6ec,stroke:#7fb08a
  class int,uart hw
  class gyro,rx task
  class imu,control,radio sch
```

*Trigger chain example. Solid: triggers. Dashed: links. Orange: hardware. Yellow: driver tasks. Green: schedules*

Triggers and links are independent. A link passes values, but neither starts nor delays a schedule.

## Preemption

Without preemption, a fast control loop would wait for every slow function that happens to run. Preemption prevents this: a task that becomes ready interrupts any task with lower priority at once. Lower priority tasks use the time that remains.

```mermaid
---
displayMode: compact
---
gantt
  dateFormat x
  axisFormat %-L µs
  tickInterval 50millisecond
  section Fast
  run 1 :a1, 0, 20ms
  run 2 :a2, 125, 20ms
  run 3 :a3, 250, 20ms
  run 4 :a4, 375, 20ms
  section Control
  run 1 :b1, 20, 105ms
  run 1, continued :b2, 145, 55ms
  section Host
  runs :c1, 200, 50ms
  continued :c2, 270, 30ms
```

*Preemption example. "Fast" and "Control" are schedules, "Host" is host communication. The fast schedule triggers the control schedule in run 1, and interrupts it in run 2*

- **Rate order.** A faster schedule needs a higher priority. In the opposite order, the slow schedule delays the fast one by its complete execution time.
- **Equal priorities.** Tasks with equal priority do not interrupt each other and share no time slices. Each runs until it waits or a task with a higher priority interrupts it. After that interruption, the other task can continue first.
- **Cost.** An interruption costs two task switches, and the interrupted code has to come from the flash again. Two schedules with a timer each keep the same offset from start to start, so one can interrupt the other in every run: 3.6 percentage points of load in a test with two schedules of 8 kHz on an STM32F746. A schedule that follows the other one (`sch_decim`) starts after its run instead, and is not interrupted by it. It also stops with it, so an output that has to continue without the control loop keeps its own timer.
- **Overload.** One trigger during a run is stored, and the next run follows at once. Further triggers during that run are lost, so an overloaded schedule skips runs instead of building up a queue. That is the [fault](observation.md#fault-monitoring) `sch.lost`.

## Priority bands

Control must continue while a host transfers files or a recording is written. The task priorities therefore form bands by function class:

```mermaid
flowchart TB
  i["Interrupts<br/>short: store data, notify a task"]
  s["Sensor drivers"]
  c["Schedules<br/>8 levels, set by the configuration"]
  r["Receiver drivers"]
  h["Communication and storage"]
  l["Load and diagnostics"]
  i --> s --> c --> r --> h --> l
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  classDef task fill:#fff3c4,stroke:#b8962e
  classDef sch fill:#eaf6ec,stroke:#7fb08a
  classDef low fill:#eeeeee,stroke:#555555
  class i hw
  class s,r task
  class c sch
  class h,l low
```

*Priority bands, highest first*

| Band | Rationale |
| ---- | --------------- |
| Sensor drivers | A late sample delays the control loop that depends on it |
| Schedules | They have deadlines. The configuration knows their order, the firmware does not |
| Receiver drivers | Commands arrive much slower than control runs, and buffers hold the received bytes |
| Communication and storage | No deadline. This band slows down first under high load |
| Load and diagnostics | Runs once at startup, then prints timing figures |

A sensor driver interrupts a schedule of any level. The task that feeds the [watchdog](safety.md#watchdog) is between the receiver drivers and communication. [Task priorities](../implementation/task_priorities.md) lists the actual tasks and numbers.

## Schedule start

A module must not run before its inputs exist. All schedules in a stage therefore start together at the stage end, after link connection and module initialization:

```mermaid
sequenceDiagram
  participant L as Loader
  participant S as Schedule
  participant Q as Source
  L->>S: create
  L->>Q: create
  Q->>S: trigger
  Note over S: ignored
  L->>L: connect links
  L->>L: initialize modules
  L->>S: start
  Q->>S: trigger
  Note over S: first run
```

*Stage load sequence*

- A module runs only in a schedule of its own [stage](startup.md#stages), so a later stage runs no code in an earlier one.
- A schedule of a later stage can follow a running one. The kernel counts the runs of the source from the start of the later stage on, and triggers after the last module of the source. If the later stage fails to load, nothing is triggered.
- Driver tasks start during the load already, before the stage end.

## Data exchange between schedules

A lock would let a slow task block a fast one. Schedules therefore exchange values without locks, and the reader takes the present memory content:

| Data | Guarantee |
| ---- | --------- |
| Single value | Always complete, from the last finished write |
| Several values, such as three axes | None as a set: values from two runs can mix when the writer interrupts the reader |
| Permit, heartbeat | Safe when mixed, since each half carries its own time stamp |

A few operations must not be interrupted, such as an output update. They mask interrupts for some instructions. The interrupts of the system time and of the watchdog continue, so time measurement stays correct.

## Fault protection

A stopped or late schedule raises no exception by itself: its outputs keep their last values. The table lists the effects and the available protection. [Safety concept](safety.md) covers all other faults.

| Fault | Effect | Protection |
| ----- | ------ | ---------- |
| Source stops | The schedule stops. Outputs keep their last value, also one that reports good health | A permit, the right to drive a dangerous output, expires after 200 ms. A [heartbeat monitor](arming.md#criteria-from-another-schedule) in another schedule reports the stop, unless the stopped schedule triggers it |
| Execution time above the period | Lost runs. Filters and integrators calculate with a wrong period | None. The log shows maximum period and execution time |
| Endless loop in a module | The schedule and all tasks with equal or lower priority stop | The [watchdog](safety.md#watchdog) stops all outputs after about 0.5 s. Before, in schedules with a higher priority, permits expire and heartbeat monitors report the stop |
| Wrong priority order | A slow schedule delays a fast one | None. The log shows the measured periods |
| Stack overflow | Damaged memory behind the stack | A check at each task switch finds most cases and stops the firmware |
| Full log | Lost log lines, counted | Schedules never wait for the log: only the load and the timing output do. Tests and simulation stop at any other call that waits |

The log prints timing figures for each schedule, see [Schedule timing](../runtime_log.md#schedule-timing).
