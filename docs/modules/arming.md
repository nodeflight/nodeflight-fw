# Arming and heartbeats

Netlists and limits for permits and heartbeats. [Arming](../system/arming.md) describes the concept, the arming sequence and the inputs of the gate.

## Arming gate

The example arms by two switches, with the throttle down and a working radio link:

```
mod sw_arm threshold_f radio rx.ch5 0 0.2
mod sw_pre threshold_f radio rx.ch6 0 0.2
mod thr_up threshold_f radio rx.ch3 -0.95 0.02

mod thr_low not_b radio thr_up.out
mod link_ok not_b radio rx.failsafe

mod gate arming_gate radio sw_pre.out sw_arm.out thr_low.out link_ok.out
```

"Whole sequence" means: both switches off, `pre_arm` on, then `arm` on.

| Situation | Effect |
| --------- | ------ |
| `pre_arm` off while armed | None |
| Throttle up while armed | None |
| Both switches on in the same run, such as at transmitter start | Not armed until both have been off |
| `arm` on with the throttle up | Not armed, also not after the throttle goes down. Whole sequence needed |
| Failsafe while armed | Disarmed. Whole sequence needed, also after the link returns |
| `pre_arm` still on after a disarm | Not armed by `arm` until both switches have been off |
| Schedule `radio` stops | The permit ends after 200 ms. `dshot` sends stop from then on |
| Schedule `radio` returns after less than 200 ms | None |
| Schedule `radio` returns after 200 ms or more | Not armed. Whole sequence needed |
| Schedule of a `dshot` returns after less than 200 ms | None |
| Schedule of a `dshot` returns after 200 ms or more | The gate stays armed, but this output sends stop until a disarm. Whole sequence needed |

| Configuration rule | Background |
| ------------------ | ---------- |
| Combine several criteria with `and_b` | A module that has not run gives false and prevents arming |
| Link a true parameter for a missing condition | The criteria have no default, so the choice is visible |
| Add a [heartbeat](#heartbeat-of-a-schedule) for a criterion from another schedule | The criterion keeps its last value after a stop, also true |
| Run the gate more often than every 200 ms | The gate never arms otherwise. Without frames, `crsf` triggers every 100 ms and `fport` every 50 ms |

A monitor or a recorder shows a permit only through `arming_to_bool`.

## Host requests while armed

One line in the stage of the gate blocks parameter writes, the restart and the boot loader start on every NFCP port while the permit is valid:

```
mod - nfcp_armed gate.out
```

| Situation | Requests |
| --------- | -------- |
| Gate disarms | Accepted from the next request on |
| Schedule of the gate stops | Refused for up to 200 ms, until the permit ends |
| Stage of the gate does not load | Accepted |
| Line is missing | Accepted, also while armed |
| Permit from `arming_always` | Always refused. A restart needs the reset pin or the power |
| Several lines | Refused while one of the permits is valid |

Files stay open to the host: a change of the configuration applies at the next start. [Write protection](../system/host_access.md#write-protection) lists the other source of a block.

## Permits without a sequence

`arming_always` and `arming_from_bool` issue permits without the sequence. Motors can start as soon as the netlist is loaded or a switch is on. They suit a test bench, or a device that cannot hurt anyone. Both are of the class `dangerous` and write a line to the log at the load.

A motor output whose own schedule has stopped for 200 ms or more stays off until its permit has been invalid once:

| Permit from | Output turns on again |
| ----------- | --------------------- |
| `arming_gate` | After a disarm and the whole sequence |
| `arming_from_bool` | After its input has been false, then true |
| `arming_always` | After a restart. While its own schedule runs, its permit is never invalid |

## Heartbeat of a schedule

The source belongs to the monitored schedule, the monitor to the reading schedule:

```
mod control_beat heartbeat_source control
mod control_ok heartbeat_monitor radio control_beat.out 0.01
```

`control_ok.healthy` belongs to the run criteria of the gate, or selects a fallback value with `select_f`.

| Statement | Proven |
| --------- | ------ |
| The source ran less than `max_age` ago | Yes |
| This run was complete | No |
| The health input was true in this run | Yes, with `heartbeat_source_gated` |
| The values of the schedule are correct | No |
| Modules after the source ran | No |
| The monitored schedule runs, after the monitor itself has stopped | No. `healthy` keeps its last value, also true |

A source after the control modules issues its heartbeat only once they have returned.

**A monitor never reports the stop of a schedule that triggers its own schedule**, directly or through `sch_decim`. Such a configuration loads without an error. If the gate shares the schedule of the monitor, its permit ends after 200 ms in this case. A `servo` there repeats its last pulse.

| Property | Value |
| -------- | ----- |
| Range of `max_age` | 0.001 to 60 s, rounded to 1 ms |
| Lowest useful `max_age` | Longest time between two runs of the source, plus 1 ms |
| Reaction time | Up to `max_age` plus one period of the monitoring schedule |
| Damaged memory | Zeroed memory is never a heartbeat. If one of the two words is overwritten with a random value, it is a heartbeat with a probability of at most 1 in 70,000 |

A configuration without a monitor loads. The target project decides which values need one.

## Servo with a permit

`servo` has no permit input. Where its position is safety critical, two modules in the same schedule select a safe value without a valid permit:

```
var safe_position float 0

mod permitted arming_to_bool control gate.out
mod position_out select_f control permitted.out position.out @safe_position
mod - servo pwm_1 control position_out.out
```

The three lines stay in this order, so that the servo gets the choice of the same run.

| Situation | Servo |
| --------- | ----- |
| Valid permit | `position.out` |
| No valid permit | `safe_position`, from the next run of `control` on |
| Schedule of the gate stops | `safe_position`, after 200 ms |
| **Schedule `control` stops** | **Repeats its last pulse**, whatever the permit is |
| Schedule `control` returns, gate still armed | `position.out` at once, without a new sequence |

`safe_position` is a parameter, and the target project decides its value.

## Modules

<!-- moddoc: chapters arming -->

<!-- moddoc: chapters heartbeat -->
