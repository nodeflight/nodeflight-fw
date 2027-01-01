# Timing and faults in the log

What the log of a running device shows at regular times. [Observation](system/observation.md) describes the concept, and [Load errors](load_errors.md) the messages of the start.

## Schedule timing

The configured rate of a source is nominal. Each schedule measures what it reaches, from the start of its stage, and the log prints it 1 s after start and then every 10 s:

```
....schedule ......runs ..period .....max ....exec .....max
fast                500     2124     2165        0        1
```

| Column   | Meaning                                                                          |
| -------- | -------------------------------------------------------------------------------- |
| `runs`   | Runs since start, saturates at 2^32 - 1, after 6.2 days at 8 kHz                 |
| `period` | Time between the starts of the last two runs, in µs                              |
| `exec`   | Time of the last run in µs: all modules, and the monitors and recorders that sample it |
| `max`    | Maximum of the column before it since start, the first runs included; never reset |

- `-` marks a figure without a value: a period needs two runs, an execution time one.
- Durations are valid below 2^32 µs, about 71 minutes.
- In a [simulation](simulation.md) the periods are in simulated time and the execution times are those of the build machine.

## Faults

The firmware counts what is wrong in every configuration. The first occurrence of a fault has its line in the log within 0.1 s, with an exception of 10 s after [49.7 days](system/time.md#two-clocks). While the fault goes on, one line every 10 s has the number of times since the last one:

```
[fault]: serial.lost usart3 x1
[fault]: serial.lost usart3 x412
```

A fault is information only. It changes no output and no permit. [`fault_report`](modules/recorder.md#fault-report) keeps the faults of each start in a file.

| Fault | Of | Meaning | Counted |
| ----- | -- | ------- | ------- |
| `dshot.rate` | `dshot`, `dshot_bidir` | The schedule is faster than the frames, so some runs send none. The log has a line with the ratio | Once at the start |
| `recorder.lost` | `recorder` | The disk was busy for longer than the [buffer](modules/recorder.md#buffer-size) lasts, or the last file was still closing | Each missing sample |
| `sch.lost` | Schedule | A trigger came while a run was already waiting: the schedule is [overloaded](system/scheduling.md#preemption) | Each time, also if several runs in a row are lost |
| `sensor.spi` | Motion sensor | A transfer of a sample failed | Each sample |
| `sensor.start` | Motion sensor | The chip does not start, or is another one. The log has a line with the reason | Each change of the reason, not each attempt |
| `sensor.stopped` | Motion sensor | No interrupt for 2 ms: the module starts the chip again | Each restart |
| `serial.lost` | Serial port | The module reads too slowly, or the interrupt comes too late | Each byte of a full buffer. One per overrun, which can lose more bytes |

A USB port loses no bytes: the host waits.
