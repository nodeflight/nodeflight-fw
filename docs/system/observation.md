# Observation

A fault that appears only in operation needs data from exactly that moment. Four functions observe a running system, and none may delay control functions:

| Function | Content | Destination | Host necessary | On overload |
| -------- | ------- | ----------- | ------------ | ----------- |
| Log | Text lines: start, errors, timing | Serial port, USB, host protocol | No | Lines are lost and counted |
| Fault monitoring | Number of times that each fault has occurred | Log, and a storage if one is set | No | Counts are complete, lines can be late |
| Monitor | Values from one schedule | Host protocol | Yes | Samples are lost, and the gap is visible |
| Recorder | Values from one schedule | File on a volume | No | Samples are lost, and the gap is visible |

## Sampling

Values from different moments give a false picture. Monitor and recorder therefore take all values in the task of the observed schedule, after its last module:

```mermaid
flowchart LR
  subgraph s["Schedule run"]
    direction LR
    m["Modules"] --> tap["Tap<br/>copies values"]
  end
  tap --> buf["Buffer"] --> task["Task below<br/>all schedules"] --> out["Host or file"]
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef data fill:#fff3c4,stroke:#b8962e
  class m,tap mod
  class buf,task data
  style s fill:#eaf6ec,stroke:#7fb08a
```

*Sample path. Only the tap runs inside the schedule*

- **Complete samples.** All values from modules in the observed schedule belong to the same run.
- **Buffer size.** The buffer holds samples while the link or the card is busy. A memory card can pause for hundreds of milliseconds, so a recorder needs a larger buffer than a monitor.
- **Execution time.** A tap adds its copy time to each observed run.

## Monitor

The configuration reserves only the buffer. The host selects schedule and values in operation, so an unexpected question needs no new configuration.

## Recorder

The configuration selects schedule, values and a start condition. The recorder therefore works without a connection, such as in flight. Each start creates a new file with the next number.

The file format is identical for recordings and [simulation](time.md#simulated-time) results. A recording can therefore also serve as simulation input.

## Log

A log that waits for a slow output would stop the function that writes to it. A line therefore enters a short queue or is dropped, and a low-priority task sends it. The load and the timing table are exceptions: they wait, since no schedule depends on them.

The log needs an output module. Lines before its creation are lost, so it belongs at the start of the first stage.

## Fault monitoring

A log line for each failed transfer would fill the log and take time from the part that fails. That part therefore only adds 1 to a counter, in a single step that never waits. A task of its own looks at the counters every 100 ms and writes the lines, to the log and to a storage if a module offers one.

- A new fault has its line at once. While it goes on, it has one line every 10 s with the number of times since the last line.
- With the module [`fault_report`](../modules/recorder.md#fault-report), the storage is a file on a memory card for each start.
- A line that the storage cannot take comes later, with all occurrences until then.

A fault is what is wrong in every configuration, such as a failed transfer. A lost radio link is not one: the configuration can expect it.

Faults are information. Safe behaviour comes from the part that has the fault, such as a sensor that no longer triggers its schedule. It never depends on the counters.

## USB functions

One USB connector carries several functions at the same time:

| Function | Use |
| -------- | --- |
| Two serial ports | Host protocol and log, independent from each other |
| Disk | Volume [export](storage.md#volume-access) to a computer |

The configuration selects the functions. Some chips have too few USB endpoints for all of them, and the load reports this as an error.

[Monitors](../modules/host.md#monitors), [Recorders](../modules/recorder.md) and [Log over USB](../modules/host.md#log-over-usb) describe the configuration.
