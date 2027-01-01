# Tests

How the tests of the repository run, and how to add one. They run on the computer. [Tests on a board](board_tests.md) need hardware, and the build does not run them.

## Report

`ninja test` builds and runs the tests and writes `test_report.log` to the root of the repository. The output of a failed test is in the report. The default build includes the report.

| Command | With a failed test |
| ------- | ------------------ |
| `ninja test` | Succeeds, and the report holds `FAIL` |
| `./build.sh` | Prints the report and exits with 1 |

The tests use the test support of lead-lib, `tests` of `lib.lang.c.mod`. The recipe *Running Tests* of the lead-build documentation describes it.

## Runs

Each test runs once, in a build step of its own (`builddef/lib/testrun/`), which writes exit status, time and output to `out/test/results/`.

- **Parallel:** ninja runs as many tests at a time as it has jobs, beside the other steps. `ninja -j6` limits both. A test therefore has to pass on a busy computer, and must not share a fixed file or socket name with another test.
- **Time limit:** 300 s for each test (`builddef/lib/testlimit/`, set in `builddef/build.pbb`). A test that hangs is killed with SIGKILL and fails with `killed by signal KILL`. To debug a test, run its program in `out/test/testcases/` itself.
- **Repetition:** a test runs again when its program or one of its `deps` changes, and in every build until it has passed. To repeat a passed test, delete its file in `out/test/results/`.

The target `requirements`, and with it `site`, builds and runs the tests as well: the [verification summary](../../design/format.md#test-report) uses the same results.

## Tests in C

The unit tests use the framework [greatest](https://github.com/silentbicycle/greatest), a header in `vendor/greatest`. A module lists them beside its sources, in `tests` of its `lib.lang.c.mod`, as `src/lib/lib.pbb` does:

```
lib.lang.c.mod {
    src = ["${cwd}/crc.c", "${cwd}/hdlc.c", "${cwd}/sha256.c", "${cwd}/strops.c",];
    tests = ["${cwd}/test/crc_test.c", "${cwd}/test/sha256_test.c",];
}
```

- **Program:** each test file is a program with its own `main()`, `out/test/testcases/<path of the file without .c>`. It passes when it exits with 0.
- **Linked code:** every object of the target `test` in `builddef/targets.pbb`. This is the [native target](../native_target.md) without the `main()` of the firmware: `src/core/start.pbb` leaves `src/core/main_entry.c` out.
- **New file:** run `./configure.sh` after adding it to the `.pbb` file.

## Scenarios

The scenarios of `scenarios/` describe a test in sentences that can be read without its code: Given, Then (the precondition), When (what is done), Then (the change). [behave](https://behave.readthedocs.io) runs them on the [native target](../native_target.md), in simulated time if they do not ask for real time. The [report of the requirements](../install.md#report-of-the-requirements) shows the text of each scenario and the log of its run.

`tools/scenarios/install.sh` installs behave once into `assets/scenarios/`, with fixed versions. Run `./configure.sh` afterwards. Without it, the report shows the scenarios as "not run".

| Path in `scenarios/` | Content |
| -------------------- | ------- |
| `<part>/*.feature` | Scenarios. Each file is a program of the report, and has an entry in `builddef/scenarios.pbb`: in `boards` if one of its scenarios has the tag `@board`, else in `computer` |
| `steps/generic.py`, `steps/host.py` | What each sentence does: the test case with its other files, a second load with a change, variables and outputs, and files, a restart and refused requests |
| `device.py`, `board_device.py` | Device that runs the scenario: the program on this computer, or a board |
| `base/` | Netlist for this computer and for each board with what every test case needs: NFCP, a monitor, and the schedules `fast` (1 kHz) and `slow` (100 Hz) |
| `review_log.py` | Format of the log |

- **Requirement:** a tag directly above the scenario, `@nffwfun-calc-6:1`, with the revision behind the colon.
- **Fixture:** the tag `@fixture` runs the scenario with the firmware of the [driver tests](board_tests.md), a test build. It has two nodes for a scenario, which a variable commands: `test_schedule` stops a schedule, and `test_fault` reports a fault. No firmware of a target has them. The log of each scenario names its firmware.
- **Disk:** the tag `@disk` gives the firmware of `@fixture` an empty writable disk `/ext`. It can stand beside `@real_time`.
- **Real time:** the tag `@real_time` runs the scenario with the firmware of `@fixture` and without simulated time, for what measures in the time of the RTOS, such as the loss of a receiver. Other faults can be in the log then, such as a lost run on a busy computer, so a check of the log names its fault. `./configure.sh -A no_real_time=1` leaves these scenarios out, as the [build on GitHub](../install.md#build-on-github) does.
- **Boards:** the tag `@board` runs the scenario on the boards as well, see [Scenarios on a board](board_tests.md#scenarios-on-a-board). Without it, the scenario runs on this computer only, and the report waits for no board.
- **Serial port:** with `@fixture` or `@real_time`, the port `host_tty_loop` takes the data of a receiver. `the CRSF receiver sends channel 1 at 1 and channel 2 at -1` sends one frame, and the receiver has handled it before the simulated time goes on. With `every 20 ms` at the end, it sends again and again, which needs real time. All other channels are at 0. `these bytes arrive at the serial port` has the bytes as hex in a text below, for a frame without channels or a damaged one, and a comment in the scenario says what they mean.
- **Test case:** a netlist of about 10 lines in the scenario. It is a file of its own on the device, `/int/testcase.nfnet`, so a load error has the line of the text. Its schedules follow `fast` or `slow` with `sch_decim`.
- **Steps:** generic, and each fails if it had no effect. Only `ms pass` lets time pass. In real time and on a board it waits until the recorded schedule has had its runs, and fails if they are missing 1 s after the time. A check without a recorded run, or with a lost one, fails.
- **Not supported:** `Background` and `Rule`, which put a part of a scenario in another place of the file.

One file also runs alone:

```
ninja out/test/testcases/scenarios/fundamentals/filter
out/test/testcases/scenarios/fundamentals/filter
```

## Tests in Python

The tests of the generators and tools are programs of the report as well. They are `builddef/lib/*/*_tests.py` and `tools/*_tests.py`, and use `unittest`. The package `pytest` is not needed.

`builddef/tests.pbb` lists them:

| Field of `pytest { ... }` | Content |
| ------------------------- | ------- |
| `tests` | Test files. Each passes when it exits with 0 |
| `pythonpath` | Directory of the module that a test imports |
| `deps` | Files that run the test again when they change |

One test also runs alone, such as the one of the [packet definitions](packet_definitions.md):

```
python3 builddef/lib/structpack/structpack_tests.py
```
