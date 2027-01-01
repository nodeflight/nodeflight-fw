# Time and simulation

An application should give the same result on a computer as on the device, so faults can be found before a test on hardware. The firmware separates the time that a calculation uses from the time that hardware needs. The simulation replaces only the first one.

## Two clocks

| | Model time | RTOS time |
| - | - | - |
| Purpose | Control calculation | Waiting for hardware and tasks |
| Used for | Schedule periods, sample time stamps, age limits, permits, heartbeats | Timeouts, delays, execution time, log time |
| On a device | Microsecond counter | System tick and microsecond counter |
| In a simulation | Advances from run to run | Computer clock |

```mermaid
flowchart LR
  hw["Microsecond counter"] --> mt["Model time"]
  hw --> rt["RTOS time"]
  sim["Simulation clock"] -. "replaces the counter" .-> mt
  mt --> calc["Schedules, filters, samples,<br/>permits, heartbeats"]
  rt --> wait["Timeouts, delays,<br/>load figures, log"]
  classDef hwc fill:#fdf0e3,stroke:#d09a6a
  classDef sch fill:#eaf6ec,stroke:#7fb08a
  classDef data fill:#fff3c4,stroke:#b8962e
  class hw,sim hwc
  class mt,rt data
  class calc,wait sch
```

*Clock sources. Dashed: simulation only*

The firmware keeps both clocks as separate types, so the compiler rejects a mix.

Some times start again from 0 when a device runs long without a restart:

| Time | Starts again after | Effect |
| ---- | ------------------ | ------ |
| Time in the log and in the [fault report](../modules/recorder.md#fault-report), `uptime_ms` of the host protocol | 49.7 days | Only the shown time. Compare lines by their order |
| Time since the last line of a [fault](../runtime_log.md#faults) | 49.7 days | For 10 s, a fault that occurs again waits for its line in the log and in the fault report, up to 10 s. The same applies 49.7 days after the load, to a fault without a line so far |
| Time since the storage of the [fault report](../modules/recorder.md#fault-report) last refused a line, or since the load if it has refused none | 49.7 days | For 10 s, every line waits for the fault report, up to 10 s. The log is not affected |
| Time since a failed start of an SD card | 49.7 days | For 4 s, an access to the card fails at once, without a new start. Only if nothing has used the card since the failure |
| Model time, STM32 only | 8.9 years | Every permit ends, so motors stop, and the arming gate requires a new sequence. A monitor can report a running schedule as stopped until its next heartbeat. See also the [documented limits](safety.md#documented-limits) |

The number of runs of a schedule stops at its largest value, 2^32 − 1, and does not start again: after 6.2 days at 8 kHz. This applies to the table in the log and to `GET_SCHEDULE` of the host protocol. The schedule itself and its measured times continue.

## Simulated time

Real time makes test results depend on computer speed and load. Simulated time stands still during a run and then jumps to the next one:

```mermaid
sequenceDiagram
  participant C as Simulation clock
  participant F as Fast schedule
  participant S as Slow schedule
  Note over C: 0 ms
  C->>F: run
  C->>S: run
  Note over C: jump to 1 ms
  C->>F: run
  Note over C: jump to 2 ms
  C->>F: run
  C->>S: run
```

*Simulated run order for schedules at 1 ms and 2 ms. The fast schedule has the higher priority here*

- **Repeatable.** The same configuration with the same inputs gives identical results.
- **Same code.** Modules, links, schedules and the loader are those of the device.
- **Last digits.** A calculation with decimals can differ in the last digits between a device and a computer. The STM32F7 joins a multiplication and an addition into one instruction, which rounds once. The other chips and a computer round twice. A sine and a tangent differ because each C library approximates them in its own way: this applies to the node `sin_f`, and to the width of a notch and a band-pass filter.
- **Replaced parts.** Simulation modules take the place of sensors, receivers and hardware timers. A host or a file supplies the inputs.

A simulation does not show everything:

| Shown | Not shown |
| ----- | --------- |
| Control behaviour, module order, configuration errors | Execution time and processor load on the device |
| Arming sequence and signal loss, through input values and schedule pauses | Preemption in the middle of a run |
| Host access over the same protocol | Drivers, electrical faults, chip limits |

[Simulation](../simulation.md) describes operation, inputs and outputs.
