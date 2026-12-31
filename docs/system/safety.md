# Safety concept

Safety is a property of the complete system: hardware, configuration, operation and firmware. A requirement such as "motors off after a fault" therefore belongs to the target project. NodeFlight can also run an unsafe configuration.

The firmware has two tasks in this split. It makes a safe system possible, and it makes a configuration open to evaluation.

```mermaid
flowchart LR
  subgraph nf["NodeFlight provides"]
    direction TB
    a["Monitors and permits<br/>explicit in the configuration"]
    b["Last resort<br/>fault halt with safe output states"]
    c["Documented limits<br/>input for the evaluation"]
  end
  subgraph tp["Target project"]
    direction TB
    d["Requirements<br/>safe state for each fault"]
    e["Configuration<br/>connects monitors to outputs"]
    g["Evaluation<br/>each fault against the requirements"]
    d --> e --> g
  end
  nf --> tp
  classDef fwc fill:#eaf1fa,stroke:#7a9cc6
  classDef prj fill:#fdf0e3,stroke:#d09a6a
  class a,b,c fwc
  class d,e,g prj
  style nf fill:#ffffff,stroke:#7a9cc6
  style tp fill:#ffffff,stroke:#d09a6a
```

*Safety responsibility*

## Fault reactions

Some reactions are part of the firmware. Others exist only when the configuration connects them:

| Fault | Detection | Firmware reaction | Configuration task |
| ----- | --------- | ----------------- | ------------------ |
| Configuration error | Load | The stage does not start, see [Load errors](startup.md#load-errors) | Order stages by importance |
| Exhausted memory | Load | As configuration error. Not possible in operation | None |
| Invalid memory access, failed internal check, stack overflow | Processor and kernel | [Fault halt](#fault-halt) | Select outputs with a suitable [halt state](#output-states) |
| Stopped arming gate | Permit age | The permit expires after 200 ms | Use outputs with a permit input |
| Invalid number at `dshot` or `dshot_bidir` | Motor output | Stop command | None |
| Invalid number at `servo` | Servo output | **Pulses of the last value** | Select a safe value with [`threshold_f` and `select_f`](../modules/calculation.md#invalid-numbers) |
| Unintended start | Arming gate | None without a gate | Use the [arming sequence](arming.md#arming-sequence) for the permit |
| Radio signal loss | Receiver driver | **Report only** | Connect the health outputs |
| Stopped control schedule | Heartbeat and schedule monitor | **None without a monitor.** Outputs keep their last values | Add a [heartbeat and a monitor](arming.md#criteria-from-another-schedule), and connect the monitor |
| Sensor failure | Sensor driver | **Report in the log.** Schedules that follow the sensor stop | Monitor the schedule from one that [does not depend on the sensor](arming.md#criteria-from-another-schedule) |

## Signal loss

The last received commands stay in memory after a signal loss. A receiver driver therefore has two health outputs: signal loss for a short interruption, and failsafe for a longer one. Its schedule continues to run, so the application can react.

As an example, a driver for a 250 Hz radio link reports signal loss after 100 ms and the failsafe after 1 s.

The driver changes no command by itself. The configuration decides the reaction: disarm through the run criteria, or select fallback values. Without a connection, the application continues with the last commands.

## Fault halt

After a software fault, memory content is uncertain. The firmware therefore stops instead of continuing with damaged data:

```mermaid
flowchart LR
  f["Fault"] --> m["Interrupts off,<br/>all tasks stop"] --> h["Fault handlers<br/>set safe output states"] --> e["Halt<br/>until reset"]
  classDef bad fill:#fbe3e3,stroke:#c06060
  classDef fwc fill:#eaf1fa,stroke:#7a9cc6
  class f,e bad
  class m,h fwc
```

*Fault halt sequence*

- Output modules that need an action for their safe state register a fault handler.
- The device does not restart by itself, since a restart in motion is not a safe state either.
- With a debugger connected, a failed internal check stops the processor before the fault handlers run.

## Output states

| State | Motor output with frames | Servo output with pulses | Pin output |
| ----- | ------------------------ | ------------------------ | ---------- |
| Load until first run | No signal | No signal | Off level. Floating before its module loads |
| No valid permit | Stop command | No permit input | No permit input |
| Schedule stopped | No signal | **Last pulse repeats** | **Last level stays** |
| Fault halt | No signal | No signal | **Last level stays** |

*No signal* is safe only when the connected device has its own timeout. A motor controller for frames stops the motor after such a timeout, typically below one second. The integrator has to test this: the firmware cannot detect a controller without a timeout.

## Reset cause

An unexpected restart in operation points to a supply or software problem. The device stores no history, but it reports the cause for its last start: power, supply dip, reset pin, software or watchdog. [Reset cause](../identity.md#reset-cause) lists the detection for each CPU family.

## Configuration evaluation

All monitors, permits and reactions are visible in the configuration. An integrator can therefore follow each fault from its detection to the outputs:

1. List the faults, and the required system state for each.
2. Find the detection for each fault in the configuration.
3. Follow the links from the detection to every dangerous output.
4. Compare the output state with the requirement. [Output states](#output-states) and [Documented limits](#documented-limits) apply to every configuration.
5. Test the reaction in the [simulation](time.md#simulated-time), and on hardware without danger.

As an example, a flight controller has the requirement "motors off":

| Fault | Path in the configuration | Result |
| ----- | ------------------------- | ------ |
| Radio signal loss | Failsafe output, run criteria, gate, permit | Motors stop |
| Stopped control schedule | Heartbeat, schedule monitor, run criteria, gate, permit | Motors stop |
| Stopped control schedule, without a monitor | None | **Requirement not met:** motors continue with the last values |
| Software fault | Fault halt, no motor signal, timeout in the motor controller | Motors stop, if the controller has this timeout |

## Documented limits

The firmware has no complete protection against the faults in this table. For each one, the integrator decides whether the target project accepts it or covers it by other means:


| Limit | Effect |
| ----- | ------ |
| No watchdog | The firmware does not detect an endless loop. The loop blocks all functions with equal or lower priority. Monitors and permits work only in schedules with a higher priority |
| No memory protection between functions | A faulty module can damage any other data before the processor detects a fault |
| No plausibility check | Wrong but valid sensor or receiver values reach the control loop. The configuration can add limits and comparisons |
| No redundancy | One processor, one configuration, and no second channel |
| Unexpected interrupt, or an interrupt that cannot be masked | The firmware halts without fault handlers. Servo pulses can continue |
| Late [stack check](memory.md#task-stacks) on most CPU families | A short overflow between two task switches can damage memory unseen |
| Chip counter failure | A permit does not expire and a heartbeat does not age if the microsecond counter stops |
| Time without a restart above 8.9 years, STM32 only | The model time starts again from 0. A permit or heartbeat that its schedule neither renewed nor revoked is valid again 8.9 years after its issue, for the length of its age limit |

A measure outside the firmware, such as an independent power switch for motors, does not depend on any of these points.
