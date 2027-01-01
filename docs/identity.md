# Device identity and load status

[Identity](system/startup.md#identity) describes the purpose of the build ID and the digests. The build ID has 20 bytes and comes from the linker (`--build-id=sha1`). The firmware computes both digests with SHA-256: the config digest at load, the parameter digest on request.

Beside the identity, the device reports its version, the git commit of its build and the load status. The accessors are in `src/core/identity.h` (`identity_get_*`), for the NFCP `STATE` class.

## Build ID

The linker of every target writes a build ID note (`.note.gnu.build-id`): a SHA-1 hash over the linked program, so two builds give the same ID only for the same image. The linker scripts keep the note in flash (`src/target/cortex_m/linker/cortex_m.ld`, after the vector table; `src/target/rp2350/linker/RP2350.ld`, after the vector table and the image definition) and give its bounds as `__nf_build_id_start` and `__nf_build_id_end`; on the native target the default script of the host places the note, and `src/target/native/native.ld` gives the bounds. The firmware reads the ID from the note at run time.

The ID also covers the debug information of the ELF file. The compilers write all paths in it relative to the root of the repository (`-ffile-prefix-map` in `builddef/targets.pbb`), also those of a toolchain that is outside of it, so the same commit built in two directories gives the same ID. `configure.sh` passes the absolute paths to pb. A debugger that runs in the root of the repository finds the sources. Elsewhere, it needs the root:

```
gdb -ex "directory <repository>" <repository>/out/native/nodeflight
```

The ID in the log equals the one in the ELF file:

```
readelf -n out/native/nodeflight
llvm-readelf -n out/stm32f746xg/nodeflight.elf
```

The `build-id` of `catalog.nfcat` is read from the same file: see [Deployment catalog](catalog.md).

The internal disk holds the build ID of the program that its image was built with, in `/int/modules/build.id`: 40 lowercase hex digits and a newline. The program and `/int` are written separately, so a device can run another program than the one the module descriptions in `/int/modules/` belong to. They belong to the running program only if the file exists and equals the build ID that the device reports.

## Git commit

The build writes the commit of the work tree into the firmware as a string: the 40 hex digits of `HEAD`, followed by `-dirty` when a tracked file differs from `HEAD` (staged or not; untracked files do not count), or `unknown` outside a git work tree.

The build reads no git state. `configure.sh` computes the commit (`git rev-parse HEAD`, and `git status --porcelain --untracked-files=no` for `-dirty`) and passes it to pb as the argument `commit`. The pb language `commit` (`builddef/lib/commit/`) generates `build/<target>/nodeflight/identity_commit.c` with the string `identity_commit` (`src/core/identity_commit.h`) and compiles it on its own. The commit is part of the command line of the generator, so ninja generates, compiles and links again only when the commit passed by the last configure differs; no other object is rebuilt.

`build.sh` runs `configure.sh` before `ninja`, so each full build has the current commit. A bare `ninja` keeps the commit of the last configure: after a new commit, a checkout, or an edit of a tracked file, the string updates on the next `./build.sh` or `./configure.sh`.

The commit is part of the image, so it also changes the build ID.

## Config digest

The config digest is SHA-256 over the canonical stream of the executed configuration lines:

- Each executed line contributes its words, as split by the loader, joined by one space (0x20) and followed by one newline (0x0a).
- Lines contribute in execution order: `/int/boot.nfnet` first, then each file queued by `inc`, in the order the `inc` lines executed (first in, first out). A queued file loads after the file being loaded ends.
- Comments (a line whose first word starts with `#`) and lines without words are left out.
- A rejected line is left out. Loading stops at it, so the digest covers the lines executed before it.
- `begin` and `end` lines are ordinary lines of the stream.
- After a stop at the link resolution or at the schedules of a stage, the digest covers the lines up to the `end` line of the stage, that line included.

The words are split as `strops_split_argv()` in `src/lib/strops.c` does:

- Words are separated by spaces (0x20) only. A tab or a carriage return is part of a word.
- A line ends at its newline. A line holds at most 509 bytes without the newline and at most 32 words.
- A `"` anywhere in a word opens or closes a quoted part, as in a shell, and is dropped. Spaces inside a quoted part belong to the word: `key="a b"` gives `key=a b`, `a"b c"d` gives `ab cd`, `""` gives an empty word.
- Without a closing quote the quoted part runs to the end of the line, the newline included.

Examples of lines and their part of the stream:

| Line                         | Stream                     |
| ---------------------------- | -------------------------- |
| `per console host_stdio`     | `per console host_stdio\n` |
| `   var  x   float   1.5   ` | `var x float 1.5\n`        |
| `inc "/ext/a b.nfnet"`       | `inc /ext/a b.nfnet\n`     |
| `# comment`                  | (none)                     |

The firmware computes the digest over what it parsed, not over a value stored in a file. A host computes the same digest from the files of a deployment:

```
tools/config_digest.py deployments/native
tools/config_digest.py --stream deployments/native
tools/config_digest.py --outcome --ext <card-dir> deployments/nucleo-f722ze
```

The script maps `/int/<path>` to `<deployment>/<path>`, and with `--ext <directory>` `/ext/<path>` to `<directory>/<path>`. A missing `/int` file is an error. A file on `/ext` that does not resolve, because `--ext` is absent or the file is missing, ends the load as a file that the device cannot open does: the `inc` line that queued it stays in the stream, the file and every file queued after it do not load, and the expected outcome is a stop outside a stage at that path, line 0. `--outcome` prints the outcome after the digest: `load: complete` or `load: stopped outside a stage at <path>, line 0`. It checks the `inc` lines only; its digest equals the one of the device when the device loads the same files. It rejects NUL bytes, as the device does.

## Load status

The load status is one of:

| State          | Data                       | Set by                                                       |
| -------------- | -------------------------- | ------------------------------------------------------------ |
| running        | none                       | `identity_init()`, before the first file                           |
| complete       | none                       | `cf_init()`, after the last file                             |
| stop at line   | file, line, reason, stage  | `cf_error()`: a rejected line of a netlist                   |
| stop at link   | reason, stage              | `cf_init()` at an `end` line: the first link of the stage that does not resolve (`lk_connect()`) |
| stop at sched  | reason, stage              | `cf_init()` at an `end` line: a schedule of the stage without a period source (`sc_start()`) |

Beside the state, the status counts the started stages (`identity_get_stages_started()`): the stages started so far while running, the stages started before the end of the load in every other state. A stop after at least one started stage is a degraded run: the started stages keep running, with their schedules ([Stages](configuration.md#stages)).

The first end of the load counts; a later stop changes nothing. The config digest is final in every state but running. The reason is a copy of at most 47 characters of the logged error text; the tables of [Load errors](load_errors.md#messages) give their meaning. The line of a stop is 0 when its file cannot be opened. A stop holds the name of the stage that it leaves unstarted (`identity_get_load_stage()`), empty for a stop outside of a stage, such as a file that cannot be opened. The name is stored in the stop states only.

`src/core/identity.c` keeps the status as a tag (`identity_load_state_t`) with a union of the data of each state. `identity_get_load_reason()` returns NULL unless the load stopped, `identity_get_load_path()` returns NULL unless it stopped at a line, and `identity_get_config_digest()` returns NULL while loading.

## Log lines

At the end of the load, complete or stopped, the log shows:

```
reset: power-on
version: 0.1
build: 00873237713c1a90 27393be28749ea84d527971958a15952dc4fb90d-dirty
config: c67e5d5f74a069e6399dcf325461260e64992baabc8a2531a04e276dfa8350db
load: complete
```

| Line                                  | Meaning                                                      |
| ------------------------------------- | ------------------------------------------------------------ |
| `reset: <cause>`                      | [Cause of the last reset](#reset-cause)                      |
| `version: <major>.<minor>`            | Version of the firmware, which a [`begin` line](configuration.md#stages) has to match |
| `build: <16 hex> <commit>`            | First 8 bytes of the build ID, then the git commit           |
| `config: <64 hex>`                    | Config digest                                                |
| `load: complete`                      | Load complete; every stage started                           |
| `load: stop <file>:<line>: <reason>`  | Stopped at a rejected line                                   |
| `load: stop link: <reason>`           | Stopped at the link resolution, e.g. `Unknown nosuch.out`    |
| `load: stop sch: <reason>`            | Stopped at the schedules: `No period <schedule>`, or a constant that does not fit the period, `Cutoff too high, sch <schedule>` |
| `load: degraded, stop ...`            | A stop as above, after at least one started stage            |
| `loaded stage: <name>`                | At the `end` of a stage, after its links and schedules started |
| `WARNING: DEGRADED, stage <name> not started` | After `NodeFlight loaded`, after a degraded stop inside a stage or at its `end` |
| `WARNING: DEGRADED, stop outside a stage` | After `NodeFlight loaded`, after a degraded stop outside any stage |

A build ID shorter than 8 bytes, or none, logs as zeros. `NodeFlight loaded` comes before these lines after a complete load and after a degraded stop; after a degraded stop the warning follows it directly. Memory usage and the task trace follow in both cases. After a stop without a started stage, only the lines `reset`, `version`, `build`, `config` and `load` are logged and no schedule runs.

## Reset cause

The line `reset:` of the log and the field `reset_cause` of NFCP `STATE GET_HEALTH` tell why the device started last.

| Cause       | STM32F4, STM32F7                      | nRF52840                 | RP2350                          |
| ----------- | ------------------------------------- | ------------------------ | ------------------------------- |
| `power-on`  | Power-on                              | Power-on or brown-out    | Power-on                        |
| `brown-out` | Brown-out                             | Never                    | Brown-out                       |
| `pin`       | NRST pin                              | Pin reset                | RUN pin                         |
| `software`  | NFCP `MGMT RESET`, a debugger that resets the system | As on the STM32 | NFCP `MGMT RESET`, the boot loader after an update |
| `watchdog`  | Watchdog                              | Watchdog                 | Watchdog                        |
| `unknown`   | Low-power reset                       | Lock-up of the CPU, wake-up from System OFF | Reset by a debugger, power glitch |

- `watchdog` stays the cause over later software resets, such as the end of an update, until a power cycle or a reset by the pin. A register that a software reset keeps holds the mark: `RTC->BKP17R` on the STM32, `GPREGRET` on the nRF52840, `SCRATCH0` of the watchdog on the RP2350. With this cause, the device [starts no stage](system/safety.md#watchdog).
- On an STM32, a reset by the pin into the boot loader in ROM does not end this state: the boot loader starts the firmware over a software reset, and the chip sets the flag of the pin at every reset. A further reset by the pin ends it.
- An STM32 tells a brown-out from a power-on only if the brown-out level of its option bytes is on, and the supply stays above the level of the power-down reset. A deeper dip shows as `power-on`.
- The boot loader of an STM32 is entered, and starts the firmware, over a software reset. The first start after an update over USB shows `software`.
- The native build has no reset, and shows `unknown`.
- `brown-out` and `watchdog` are not tested on hardware, and no cause is tested on the STM32F4 and the RP2350.
