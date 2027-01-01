# Tests on a board

How to run the tests that need hardware. [Tests](tests.md) describes those on the computer.

## One board

A test on a board is a Python file with `unittest`, in `tools/board/`. The build does not run it. `tools/board_run.py` runs one or more of them, one after the other and also after a failed one, each with a time limit of 900 s (`--seconds`):
```
python3 -I tools/board_run.py --board nucleo-f746zg --port /dev/serial/by-id/<NFCP port> tools/board/<name>_tests.py
```

| Option | Content |
| ------ | ------- |
| `--board` | Name of the board in `builddef/board_tests.pbb` |
| `--port` | Port of NFCP |
| `--log-port` | Port of the log. Without it, a case that needs it is skipped |
| `--debug-port` | Serial port of the debugger. Without it, a case that needs it is skipped |

`tools/board_run.py` writes no firmware: the board already has to run the firmware of the present commit. `tools/board/device.py` gives a test its ports, and `connect()` in it fails when the device reports another commit.

The result goes to `board_results/<board>/<program>`, in place of the one before. git ignores the directory, and a file from another computer can be copied there. The next `./build.sh` takes each result for its own commit into the [report of the requirements](../../design/format.md#test-report). `builddef/board_tests.pbb` lists each test with the firmware images that it has to pass with, one for each board. A requirement that lacks only such a result "waits for a board" in the report.

## Scenarios on a board

The [scenarios](tests.md#scenarios) with the tag `@board` run on the computer and on the NUCLEO-F746ZG, the NUCLEO-F722ZE and the nRF52840-DK. `tools/board_run.py` takes their file in place of one in Python, and needs behave and the port of the log:
```
python3 -I tools/board_run.py --board nucleo-f746zg --port <NFCP port> --log-port <log port> scenarios/system/monitoring.feature
```

- **One image for each board:** `<board>-scenarios` of the driver tests has the netlists of all these scenarios in `/int/testcases.nfnet`, so a board is written once for all of them. They run side by side. A name of a schedule, node, variable or peripheral that two of them define stops the build.
- **Start:** each scenario restarts the board, so its variables have the values of the netlist. It fails if its netlist differs from the one on the board.
- **Board:** `scenarios/base/<board>/` has the netlist of the board and its [metadata](../board_metadata.md). It sets up no pin.
- **Not possible:** a scenario whose netlist does not load, one with values of a table in its netlist, and one that needs a peripheral of this computer or an input of the simulation.

## All boards in one run

`tools/board_suite.py` runs all tests of `builddef/board_tests.pbb` and the scenarios for boards, on all boards side by side:
```
python3 -I tools/board_suite.py --boards <file>
```

It builds the images, saves the flash of each board, writes each image, runs its tests, and writes the saved flash back. It ends with a table, and with exit code 0 when every test has passed and every board is restored. Uncommitted changes stop it, as the results would not count: `--trial` runs anyway. `--only <board>` selects a board.

The file, or the one that `NODEFLIGHT_BOARDS` names, is your own and stays outside of the repository. Only the boards in it are touched:
```
[nucleo-f746zg]
probe = "<serial number of the ST-LINK or J-Link>"
nfcp = "/dev/serial/by-id/<port of NFCP>"
log = "/dev/serial/by-id/<port of the log>"
debug = "/dev/serial/by-id/<serial port of the debugger>"
speed = 950
write_card = true
```

| Setting | Content |
| ------- | ------- |
| `probe`, `nfcp` | Required. The chip ID that the debugger reads has to be the one that NFCP gives, otherwise nothing is written. Firmware with an earlier NFCP does not give one: update the board first |
| `log`, `debug` | Optional. Without one, the cases that need it are skipped |
| `speed` | Optional: clock of the debugger in kHz |
| `write_card` | Optional: permits the tests that write to the SD card, and replace files of their own on it. Without it, they do not run |

| Event | Behavior |
| ----- | -------- |
| A test fails | The next one runs |
| The board does not answer with the new image, or after a test | Its other tests do not run, and the board is restored |
| A write fails, or the flash differs after the restore | Nothing more is written to this board. The other boards go on |
| Ctrl-C | The running test ends, and each board is restored. A write is not interrupted |
| The computer loses power | The next run refuses the board |

After a failed write or a loss of power, `--restore <board>` writes the saved flash back. The last three saved flashes of each board are in `~/.local/state/nodeflight/boards/<serial number>/`, readable only by you: they can contain the configuration of the board. The option bytes, the UICR and the SD card are not saved, and the script never writes the first two.

Do not put a board into the file that can move or heat something, such as a flight controller with motors: the images start outputs. On the NUCLEO-F722ZE, no image uses PA0 and PB0, which have servos on the boards for the tests (`tools/structure_tests.py`).

## Reference setup for the load

`applications/reference_load/` is an application for load measurements: a control loop at 8 kHz and 2 kHz from general nodes. It makes its own signals and needs no wiring.

| File | Content |
| ---- | ------- |
| `reference.nfnet` | The two schedules and their nodes. A change of it changes what a measurement means |
| `around.nfnet` | The load beside them: a recording while the parameter `ref_record` is true, and 4000 log lines per second |
| `nucleo-f746zg.nfnet` | `/ext/nf/main.nfnet` for the deployment of the same name: the timer, and the two files above |

`tools/board/processor_load_tests.py` measures it in about 2 minutes, see [One board](#one-board): alone, with live values, a recording, a file transfer and a full log beside it, with a reported fault in each run, and beside a task of lower priority that never pauses. It prints the runs, the largest period and the largest execution time of each schedule. It needs a card and the firmware `nucleo-f746zg-load` of the driver tests, which loads `/ext/nf/load.nfnet` in place of `main.nfnet`. The test writes about 2 MB to the card, and leaves `main.nfnet` as it is.

`tools/board/interval_host_tests.py` measures the jitter of its 8 kHz schedule in about 2 minutes: the shortest and the longest time between two runs, at the place of a motor output. It needs the firmware `nucleo-f746zg-interval`, which has the setup in `/int`, and writes nothing to the card. `tools/board/interval_card_tests.py` does the same beside a recording of 10 s, which it removes again.

To run the setup by hand, write the files to `/ext/nf/` of the board with `tools/nfcp_put.py` and reset the board. NFCP `STATE GET_SCHEDULE` and the log give the same figures.

## Test of the gates

The targets `gate-test-<chip>` build a program that tests the protection of the kernel (`src/integration/gate.h`) on a board, in place of the firmware. It takes the privilege from two tasks, interrupts each step of a call, and makes one forbidden access per start. It restarts itself after each of them. The log goes to the serial port of the debugger on the board, with 1000000 baud:

| Target | Board |
| ------ | ----- |
| `gate-test-stm32f746xg` | NUCLEO-F746ZG |
| `gate-test-nrf52840` | nRF52840-DK |

1. Start to record the serial port.
2. Flash the program. The test starts by itself after 5 s, and its watchdog with it; a reset by the button starts it again from the beginning. On the nRF52840 only the button stops the watchdog: press it, and flash the next program within these 5 s.
   ```
   ninja gate-test-stm32f746xg
   python3 -I tools/flash_stm32.py stm32f746xg out/gate-test-stm32f746xg/nodeflight.hex
   ```
3. Stop the recording after the line `gate-test: end: cases <n>`, or after a line `gate-test: stop: ...`.
4. Evaluate the log, with the ELF file of the same build:
   ```
   python3 -I tools/gate_test_evaluate.py out/gate-test-stm32f746xg/nodeflight.elf <log>
   ```

The tool prints one verdict per test, and exits with 0 only when all of them are `PASS`. The target itself does not judge the results. The board has no firmware afterwards: deploy it again.
