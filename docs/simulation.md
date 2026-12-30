# Simulation

A simulation runs a configuration on the build machine in simulated time. The modules, schedules and links are those of the firmware; the program is the [native target](install.md#native-target). The time stands still while a module runs and jumps from one run to the next, so the results depend on the netlist and the inputs only, not on the speed or the load of the machine. Two simulations of one configuration with the same inputs give identical output files.

Two modes exist:

| Mode        | Selected by                         | Inputs and outputs                                  |
| ----------- | ----------------------------------- | --------------------------------------------------- |
| Batch       | `NODEFLIGHT_SIM_DURATION_US` is set | [Records](record_format.md), files `.nfrec`         |
| Interactive | otherwise                           | NFCP on a Unix socket: classes `SIM` and `MONITOR`  |

## Netlist

These modules, on the native target only, take the place of the hardware:

| Line                                         | Function                                                     |
| -------------------------------------------- | ------------------------------------------------------------ |
| `mod - sch_sim <schedule> <frequency>`       | Drives a schedule in simulated time, 1 to 1000000 Hz         |
| `mod - sch_sim_pause <schedule> <after> <until>` | Skips the runs of the schedule from `<after>` to `<until>`, in µs |
| `mod <name> sim_in_f <schedule> <input>`     | A `float` input, in place of a sensor or receiver; output `out` |
| `mod <name> sim_in_b <schedule> <input>`     | A `bool` input, such as a switch; output `out`               |
| `mod - sim_out_f <schedule> <record> <link>` | A `float` that batch mode records on each run of the schedule |
| `mod - sim_out_b <schedule> <record> <link>` | A `bool`, recorded in the same way                           |

`<input>` and `<record>` are channel names, 1 to 64 bytes of printable ASCII without spaces, unique among the inputs of both types and among the recorded values of both types. A value never changes its type: a `bool` for a `float` input, or the reverse, is an error. The reference is in [NodeFlight modules](module_descriptions.md).

`deployments/native-sim/boot.nfnet` is a complete example: a closed loop at 1 kHz whose output follows the input `setpoint`, and an observer at 50 Hz.

## Time

The first `sch_sim` line makes the [model time](module_structure.md#model-time-and-rtos-time) simulated, from 0. All that modules calculate from time follows it, such as `time_diff_f`, permits and heartbeats. Nothing runs before the load has ended.

- Run n of a schedule is due at n / `<frequency>` seconds, from run 0 at time 0. The due times are exact fractions: they do not drift, and schedules at 3 kHz and 1 kHz meet at every millisecond.
- A clock in microseconds shows a due time rounded down: 333, 666 and 1000 µs at 3 kHz.
- Runs that are due at the same time go one after the other, by the priority of their schedules (`sch` line), highest first, and with equal priorities in the order of the `sch_sim` lines.
- A schedule that `sch_decim` drives runs as on a device: at once if its priority is higher than that of its source, otherwise after its source, and before the next `sch_sim`.
- Permits of the type `arming`, heartbeats and the wait for a dropout in `arming_gate` count whole milliseconds. A pause between two `RUN_UNTIL` ends no permit and ages no heartbeat.
- `crsf` and `fport` on a `host_socket` detect a lost link in real time and trigger their schedule themselves, so results with them depend on the machine. Use `sim_in_f` and `sim_in_b` in place of a receiver.
- A run takes no simulated time. The execution times of the schedules and the task load in the log are those of the build machine: they differ from one simulation to the next, and say nothing about a device.

At time T, every run that is due before T is done, and none that is due at T or later. A value that an input gets at T applies to the runs from T on.

An input reads 0, or false, until it gets its first value, holds each value until the next one (zero-order hold), and shows it at the next run of its schedule. The `mod` line of an input comes before the lines that use it on the same schedule.

### Pauses

`sch_sim_pause` stops a schedule for some time, for example to test the behaviour of a configuration when a receiver drops out. It follows the `sch_sim` line of its schedule:

```
mod - sch_sim loop 1000
mod - sch_sim_pause loop 500000 800000
```

- A run that is due at time t is skipped if `<after>` <= t < `<until>`. Both are whole microseconds from 0 to 2147483647, about 2147 s, and t is the exact due time.
- The due times after the pause stay: run n is due at n / `<frequency>` seconds, with or without a pause.
- Time passes in the pause. Other `sch_sim` schedules run, and the simulation reaches its end time also when no run is left before it.
- A schedule that `sch_decim` drives from the paused one gets no trigger in the pause.
- A record has no sample for a skipped run. The sample numbers have no gap, and the time of the first sample after the pause covers the pause. The times of a record count from its first sample, so a pause that starts at 0 does not show in them.
- A schedule can have several pauses, a line each, in any order. One can start at the end of another, but they do not overlap.

## Batch mode

Batch mode runs from time 0 to a given time, as fast as the machine computes, and ends the process.

| Variable                     | Value                                                                        |
| ---------------------------- | ---------------------------------------------------------------------------- |
| `NODEFLIGHT_SIM_DURATION_US` | Simulated time to run, a decimal number of microseconds; selects batch mode  |
| `NODEFLIGHT_SIM_IN`          | Input: a record, or a directory whose files `*.nfrec` are the inputs         |
| `NODEFLIGHT_SIM_OUT`         | Output: a directory, created if missing; its parent exists                   |

The first command writes an input with a step from 0 to 1 at 0.1 s, the second simulates 10 s, and the last one shows the step response:

```sh
tools/nfrec.py step --at 0.1 setpoint input.nfrec
NODEFLIGHT_SIM_IN=input.nfrec NODEFLIGHT_SIM_OUT=result NODEFLIGHT_SIM_DURATION_US=10000000 \
    tools/run_native.sh -d native-sim
tools/nfrec.py to-csv result/control.nfrec
```

`run_native.sh` builds the program and the image and gives the image to the program. Without the script, `NODEFLIGHT_L1CONF` names the image: `out/native-sim/l1conf.img`.

### Input

Each `sim_in_f` takes the `float` channel of its name, and each `sim_in_b` the `bool` channel, from any of the input files; exactly one file has it. Other channels are ignored. The files have times of their own, and each starts at time 0 of the simulation. After its last sample, a channel holds the last value. A sample that the end of the file cuts is ignored, as after a recording that ended with a loss of power.

A stimulus is an input file that the host writes: `nfrec.py step` for a step (`--type bool` for a switch), `nfrec.py from-csv` for any other signal. The firmware has no signal generators.

A record of a device or of an earlier simulation is an input too. An input whose `<input>` is the name of a channel of the record, such as `motion.gyro_x`, plays it back at the recorded times, counted from the first sample.

### Output

Each schedule with `sim_out_f` or `sim_out_b` lines gives one file, `<schedule>.nfrec`, with a channel per line. A record holds the samples of one schedule, as the runs of different schedules have times and numbers of their own. A byte of the schedule name other than a letter, a digit, `_`, `-` and `.` is written as `%` and two hexadecimal digits: `roll/rate` gives `roll%2frate.nfrec`.

A sample is taken after the last module of the run. Every run gives a sample; a run that a [pause](#pauses) skips gives none. An existing file is replaced; other files in the directory stay.

### Exit status and errors

The exit status is 0 after a complete simulation. Any error ends the process with status 1 and one line on the standard error. Output files of a failed simulation are incomplete. The log goes to the standard output, and is no part of the output files.

| Message                                                      | Cause                                                        |
| ------------------------------------------------------------ | ------------------------------------------------------------ |
| `[config error]: Missing environment variable <name>`        | `NODEFLIGHT_SIM_IN` or `_OUT` without a duration, or `sim_out_f` or `sim_out_b` lines without an output |
| `[config error]: Invalid NODEFLIGHT_SIM_DURATION_US <value>, expected microseconds` | Not a decimal number below 2^64       |
| `[config error]: Missing module sch_sim`                     | The netlist has no simulated schedule                        |
| `[config error]: Missing channel <name> in NODEFLIGHT_SIM_IN` | No input file has the channel of an input line              |
| `[config error]: Duplicate channel <name> in NODEFLIGHT_SIM_IN` | Two input files have it                                   |
| `[config error]: Invalid type of channel <name> in <file>, expected <type>` | The channel of a `sim_in_f` is not `float`, or that of a `sim_in_b` not `bool` |
| `[config error]: Input and output <file>`                    | An output file would replace an input file                   |
| `[config error]: Channels >255 on schedule <name>`           | More recorded values than a record has channels              |
| `[config error]: Schedule name >64B: <name>`                 | The name does not fit in a record                            |
| `[load error]: Stop at <file>:<line>: <reason>`              | The load stopped at a line ([Errors](configuration.md#errors)) |
| `[load error]: Stop at end of stage <name>: <reason>`        | A link or the source of a schedule is missing                |
| `[format error]: <reason> in <file>`                         | An input file is malformed, or has no complete sample        |
| `[io error]: Cannot <action> <path>: <reason>`               | The system refused to open, read, write or create a file     |

A load that stops ends batch mode, also when earlier stages have started: the degraded configuration is not the one to simulate.

## Interactive mode

In interactive mode a host controls the time over NFCP. The peripheral `host_socket` is a serial port on a Unix stream socket:

```
per ser_nfcp host_socket
var nfcp_lock bool false
mod - nfcp ser_nfcp @nfcp_lock
mod mon monitor 8 4096
```

The process listens on the path in `NODEFLIGHT_NFCP`, at most 107 bytes:

```sh
NODEFLIGHT_NFCP=/tmp/nodeflight.sock tools/run_native.sh -d native-sim
```

The simulation starts at time 0 and stands still. The host uses the class `SIM` ([NFCP specification](nfcp-specification.md), section 7.7):

1. Open a session (`MGMT SESSION_ID`), and stream the values of interest (`MONITOR OPEN`, `SET_CHANNEL`, `START`).
2. Set the inputs: `SIM SET_INPUT` with a value and the name of a `sim_in_f`, `SIM SET_INPUT_BOOL` with that of a `sim_in_b`.
3. Run: `SIM RUN_UNTIL` with the time to reach. The monitor frames arrive, then `REACHED`.
4. Repeat from step 2; parameters change with `PARAM SET`.

`sim_out_f` and `sim_out_b` lines have no effect in this mode: the host streams any module output.

A host that reads slower than the simulation computes makes the simulation wait. No monitor frame is lost, and the simulated values do not depend on the speed of the host. The process serves one host at a time; another one waits until the first disconnects. When a host disconnects during a run, the simulation runs on until the session ends, 5 s later or when the next host opens one. The socket file stays after the process has ended, and the next process on the path replaces it. A path on which a process listens, or that is not a socket, stops the load with `Socket path in use`.

Without `NODEFLIGHT_NFCP` the port is closed, so one netlist serves both modes.

`tools/nfcp_check.py` takes the socket as its port and checks NFCP against the process:

```sh
python3 -I tools/nfcp_check.py --port /tmp/nodeflight.sock --deployment deployments/native-sim
```

## Example: arming sequence

Two switches and two criteria drive the gate of [Arming](configuration.md#arming). A permit is no value to record, so `arming_to_bool` shows it. The netlist `arming/boot.nfnet`:

```
begin arming 0.1
sch radio 1
mod - sch_sim radio 100

mod pre_arm sim_in_b radio pre_arm
mod arm sim_in_b radio arm
mod arm_criteria sim_in_b radio arm_criteria
mod run_criteria sim_in_b radio run_criteria

mod gate arming_gate radio pre_arm.out arm.out arm_criteria.out run_criteria.out
mod armed arming_to_bool radio gate.out

mod - sim_out_b radio armed armed.out
end arming
```

The inputs over time, `arming.csv`. The gate arms, stays armed without `pre_arm` and `arm_criteria`, disarms without `run_criteria`, and arms again only after the whole sequence:

```csv
time,pre_arm,arm,arm_criteria,run_criteria
0,0,0,1,1
0.1,1,0,1,1
0.2,1,1,1,1
0.3,0,1,0,1
0.4,0,1,1,0
0.5,0,1,1,1
0.6,0,0,1,1
0.7,1,0,1,1
0.8,1,1,1,1
```

The commands write the input, make the image of the netlist, and simulate 1 s; `./build.sh` has built the program before:

```sh
tools/nfrec.py from-csv --type pre_arm=bool --type arm=bool --type arm_criteria=bool \
    --type run_criteria=bool arming.csv arming.nfrec
builddef/lib/l1conf/l1conf.sh image readelf arming.img out/native/nodeflight arming/boot.nfnet
NODEFLIGHT_L1CONF=arming.img NODEFLIGHT_SIM_IN=arming.nfrec NODEFLIGHT_SIM_OUT=result \
    NODEFLIGHT_SIM_DURATION_US=1000000 out/native/nodeflight
tools/nfrec.py to-csv result/radio.nfrec
```

The record has 100 samples, one per run. `armed` changes at these:

| `number` | `time_us` | `armed` | Cause                                   |
| -------- | --------- | ------- | --------------------------------------- |
| 0        | 0         | 0       | Start                                   |
| 20       | 200000    | 1       | `arm` after `pre_arm`                   |
| 40       | 400000    | 0       | `run_criteria` false                    |
| 80       | 800000    | 1       | Both switches off, then the sequence    |

## Speed

Each run of a schedule takes two task switches of the operating system, about 13 µs in total. On an AMD Ryzen 7 5800X, a configuration of 11 modules on schedules at 8 kHz and 1 kHz simulates about 8 s per second.
