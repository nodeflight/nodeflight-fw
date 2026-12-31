# Arming

A motor that starts by mistake can injure a person or damage property. A single true value must therefore never start one: it can come from a wrong link, a stuck switch or damaged memory. The firmware uses a separate link type and a fixed sequence instead.

## Permit

A **permit** is the right to drive a dangerous output. It differs from a bool in two ways:

- **Own type.** A permit connects to permit inputs only. A bool, a parameter or a host write cannot replace it.
- **Expiry.** A permit is valid for 200 ms. The issuing module renews it in each run, so a stopped schedule also ends the permit. An expired permit stays expired.

```mermaid
flowchart LR
  subgraph s1["Command schedule"]
    sw["Switches and<br/>conditions"] --> gate["Arming gate"]
  end
  subgraph s2["Output schedule"]
    m["Motor output<br/>checks each run"]
  end
  gate -- "permit,<br/>valid 200 ms" --> m
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  class sw,gate,m mod
  style s1 fill:#eaf6ec,stroke:#7fb08a
  style s2 fill:#eaf6ec,stroke:#7fb08a
```

*Permit path between two schedules*

| Event | Output reaction |
| ----- | --------------- |
| Disarm | Stop at the next output run |
| Issuing schedule stops | Stop after 200 ms |
| Output schedule stops for 200 ms or more, then returns | Stop until the permit has been invalid once |
| Damaged permit value | Stop. A permit contains two scrambled time stamps, and a random value is almost never valid |

## Arming sequence

A switch that is already on at power-up must not arm. The arming gate therefore requires changes in a fixed order:

```mermaid
stateDiagram-v2
  direction LR
  [*] --> Blocked
  Blocked --> Ready: both switches off
  Ready --> Prepared: pre-arm on
  Prepared --> Ready: pre-arm off
  Prepared --> Armed: arm on, arm criteria true
  Prepared --> Blocked: arm on, arm criteria false
  Ready --> Blocked: arm on
  Armed --> Blocked: arm off
```

*Arming gate states. In every state, a false run criterion leads to Blocked. Only Armed issues permits*

True is good for every input:

| Input | Meaning | Effect |
| ----- | ------- | ------ |
| Pre-arm | First switch | Prepares. No effect once armed |
| Arm | Second switch | On arms, off disarms |
| Arm criteria | Safe to start, such as low throttle | Checked only when the arm switch turns on |
| Run criteria | System healthy, such as a working radio link | False disarms at once and prevents arming |

- Every disarm and every refused attempt require the complete sequence again. A returning radio link therefore never restarts a motor.
- The same applies when the gate itself has not run for 200 ms.

## Criteria from another schedule

A stopped schedule leaves its last outputs in memory, and the last value may report good health. A **heartbeat** makes the stop visible: a source in the control schedule issues it on each run, and a **schedule monitor** in the reading schedule checks its age. The source belongs to the same [stage](startup.md#stages) as the monitor, or to an earlier one:

```mermaid
flowchart LR
  subgraph s1["Control schedule"]
    c["Controller"] ~~~ src["Heartbeat<br/>source"]
  end
  subgraph s2["Command schedule"]
    mon["Schedule<br/>monitor"] -- "bool" --> gate["Arming gate<br/>run criteria"]
  end
  src -- "heartbeat" --> mon
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  class c,src,mon,gate mod
  style s1 fill:#eaf6ec,stroke:#7fb08a
  style s2 fill:#eaf6ec,stroke:#7fb08a
```

*Monitored control schedule*

- The reaction time is the configured age limit plus one run of the monitoring schedule.
- The monitor and the gate belong in the same schedule.
- **The monitor needs a trigger that does not come from the monitored schedule.** A divided schedule stops together with its source, and a monitor in it reports nothing.
- The source proves that its schedule runs. It does not prove a complete run or correct values. A gated source also takes a health input, and revokes the heartbeat while the input is false.
- A heartbeat is no permit. The two types do not connect.

The output of the monitor is a bool, and the configuration decides its use. If the schedule of the monitor stops as well, the output keeps its last value:

| Use of the monitor | Monitored schedule stops | Schedule of the monitor stops |
| ------------------ | ------------------------ | ----------------------------- |
| Run criterion of a gate in the same schedule | Disarm | The permit expires |
| Selection of a fallback value, without a permit | Fallback value | **No reaction.** The last value can report good health |

[Heartbeat configuration](../modules/arming.md#heartbeat-of-a-schedule) lists the modules and the limits of the age.

## Limits

- The gate cannot detect a wrong input. A receiver that reports the arm switch as on keeps the output armed.
- Protection covers only outputs with a permit input, see [Output states](safety.md#output-states).
- Modules that issue a permit without the sequence exist for test benches. The configuration has to name them explicitly, and each writes a line to the log.
- Expiry depends on the microsecond counter of the chip.

[Arming configuration](../modules/arming.md#arming-gate) shows a netlist, and [Simulation](../simulation.md#example-arming-sequence) runs the sequence on a computer.
