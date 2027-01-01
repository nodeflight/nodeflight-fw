# NodeFlight compilation and installation

The build runs on GNU/Linux on x86_64. No support given for installing software. The software is well documented on the internet.

Following programs are required:
- `curl` and `tar` with xz support - `configure.sh` downloads the [Arm Toolchain for Embedded](https://github.com/arm/arm-toolchain) (ATfE) with them
- `pb` - [Lead Build System](https://github.com/lead-build/lead-build), generates `build.ninja`
- `ninja`
- `gcc` - for the native target, which runs on the build machine (Linux)
- `mtools` - `mformat` and `mcopy`, for the images of the internal disk

Following programs are recommedned:
- `arm-none-eabi-gdb` - debugger, not part of ATfE

ATfE builds the firmware of the Arm targets: STM32, nRF52 and RP2350. `configure.sh` downloads the version set in `tools/atfe.sh` to `assets/`, as the build for Linux on x86_64.

For loading to a devboard, use an ARM programmer of choice. For an STM32 with an ST-LINK or an nRF52840 with a J-Link, install:
- `openocd` - version 0.12 or later, and access to the USB device of the ST-LINK or J-Link

For a more generic programmer, [Segger J-Link](https://www.segger.com/jlink/) is recommended, with options for non-profit use.

The build uses lead-lib as a git submodule. Check out the submodules first:
```
git submodule update --init
```

The command is not recursive. `vendor/pico-sdk` supplies only headers to the RP2350 build, so its own submodules are not needed.

To configure and compile all targets (generates `build.ninja` and `compile_commands.json`, then runs ninja):
```
./build.sh
```

After configuring once with `./configure.sh`, compile with `ninja`. To compile a given target only:
```
ninja stm32f722xe
```

On GitHub, the workflow `.github/workflows/ci.yml` runs `./build.sh` on `ubuntu-24.04` for every push to `main` and every pull request. It installs `mtools` and the `pb` release that `PB_VERSION` and `PB_SHA256` name, fetches the submodules of the built targets with a depth of 1, and caches the ATfE archive under the hash of `tools/atfe.sh`. A new submodule that the build needs goes into the list of the step `Check out submodules`. A failed run keeps `test_report.log`, if written, as the artifact `test-report`.

The firmware of each target is written to `out/<target>/`: `nodeflight.elf`, and its images `nodeflight.bin` and `nodeflight.hex`. A target that sets a UF2 family ID (`outfmt.uf2_family` in `builddef/targets.pbb`) also gets `nodeflight.uf2`, the program as a [UF2](https://github.com/microsoft/uf2) file. For the native target, it is the program `out/native/nodeflight`. Objects are in `build/<target>/`.

`out/<target>/modules/` holds the descriptions of the modules that the target contains, one `.nfmod` file per module C file, and `units.nfunits`, the quantities that they name. The build validates them and generates the module declarations of the firmware from them, and fails on an invalid description. See [Module description format](module_description_format.md).

`out/docs/` holds the documentation: the files of `docs/`, which `docs/docs.pbb` lists, completed by the units, the [module list](module_descriptions.md) and a chapter for each module type of every target. The [module reference generator](module_description_format.md#module-reference) builds them from the module descriptions. A file of `docs/` that `docs/docs.pbb` does not list fails the build. To build the documentation only:
```
ninja docs
```

### Documentation site

The same documentation is also a site with a menu, a search and drawn diagrams. It needs programs that the firmware does not: `tools/docs/install.sh` downloads ProperDocs and Mermaid once into `assets/docs/`, with fixed versions and checksums. Without them, the build has no target `site`.
```
tools/docs/install.sh
./configure.sh
ninja site
```

Open `out/site/index.html`. A warning, such as a dead link, fails the build. `properdocs.yml` holds the menu.

The site also has the requirements and designs of `design/` and their report, see [Format of requirements and designs](../design/format.md#tools). A new file there needs a line in the menu.

### Deployments

A deployment is a directory `deployments/<name>/` with the configuration of one board, `boot.nfnet` and the files it includes. `<name>.pbb` in it names the target of `builddef/targets.pbb` that the deployment runs and the files that go to its internal disk (`/int`); `deployments/deployments.pbb` lists the deployments. `kakute-f7-hdv`, for the flight controller Holybro Kakute F7 HDV, runs on that board: see [Holybro Kakute F7 HDV](kakute-f7-hdv.md). `openfc-lite`, for the flight controller OpenFC Lite, and `pico2`, for the Raspberry Pi Pico 2, build but have not run on hardware. A new file in the directory is on the disk only once it is listed in `<name>.pbb`. A deployment that sets `board = true;` in `<name>.pbb` has a `board.nfboard`, which the build compares with `boot.nfnet` and the target (`out/<name>/board.stamp`) and fails on a difference: see [Board metadata](board_metadata.md).

The default build writes to `out/<name>/`:
- `l1conf.img`: the image of the internal disk, a FAT file system labelled `NFL1CONF` with the listed files, and the directory `modules` with the module descriptions of the target and `build.id`, the [build ID](identity.md#build-id) of the program they belong to. Its size is the region `__l1conf_start` to `__l1conf_end` of the ELF file of the target: on a chip the region `FLASH_L1CONF`, the last flash sector of the chip or the sectors of `l1conf`, generated from its hardware description into `hwdesc/memory.ld`.
- `flash.hex`, for the target of a chip: the program, and the image at the start of that region.
- `flash.uf2`, for a target with a UF2 family ID: the content of `flash.hex` as a UF2 file.
- `catalog/`: the description files of the deployment and its target, for host tooling: see [Deployment catalog](catalog.md).

The language `l1conf` (`builddef/lib/l1conf/`) makes the image and the flash files. A change of a listed file, a module description or the program rebuilds them.

### Packet definitions

A packet definition is a TOML file beside the C sources of a module. The language `sp` (structpack, `builddef/lib/structpack/`) generates a C header `<file>.h` from it, with the codec of each packet. A module registers it in its `.pbb` file, merged with the `lib.lang.c.mod` of the module:
```
lib.merge [
    lib.lang.c.mod { src = ["${cwd}/foo.c"]; },
    lib.lang.sp.mod {
        inc = ["${cwd}"];
        src = ["${cwd}/foo.toml"];
    },
]
```

`inc` lists the directories of the generated headers, `src` the TOML files. The header is written to the build directory of the target (`build/<target>/nodeflight/<path of the TOML file, .toml replaced by .h>`) and is included as `#include "foo.h"` from the C files of the module. Touching the TOML file or `structpack.py` regenerates the header. The generator writes a header only when its content changes, so only the C files that include a changed header recompile; every compile waits for the stamp `headers.stamp` that is built after all headers.

To run the tests of the generator:
```
python3 builddef/lib/structpack/structpack_tests.py
```

### Module descriptions

A module C file has a description `<file>.nfmod` beside it, registered in the `.pbb` of the module with `lib.lang.moddesc.mod` (`builddef/lib/moddesc/`). The build generates the declarations of its module types from it: `<file>_md.c` and `<file>_md.h` in the build directory of the target, beside the path of the C file, and per target the table `moddesc/module_index.c`. The format, the generated files and the registration are in [Module description format](module_description_format.md). A peripheral driver C file has a description `<file>.nfperiph` beside it as well, registered in `peripherals` of `lib.lang.moddesc.mod`, from which the build generates its peripheral type declaration: see [Peripheral type descriptions](peripheral_descriptions.md). To run the tests of the parser (`builddef/lib/kdl.py`) and the generator:
```
python3 builddef/lib/moddesc/moddesc_tests.py
python3 builddef/lib/moddesc/moddoc_tests.py
```

### Hardware descriptions

Each family of chips has a hardware description `<family>.nfchip` in its platform directory, registered in the `.pbb` of the family with `lib.lang.hwdesc.mod` (`builddef/lib/hwdesc/`). The build generates the tables of the peripheral instances and resources of the target's chip from it: `hwdesc/peripheral_index.c` and `hwdesc/resource_index.c` in the build directory of the target; for an Arm chip also `hwdesc/memory.ld`, the memory regions of the link, from the `flash` and `ram` nodes of the chip. The format and the checks are in [Hardware descriptions](hardware_descriptions.md). To run the tests of the generator:
```
python3 builddef/lib/hwdesc/hwdesc_tests.py
```

### Unit tests

The unit tests use the test support of lead-lib (`tests` of `lib.lang.c.mod`, the recipe *Running Tests* of the lead-build documentation) and the header-only framework [greatest](https://github.com/silentbicycle/greatest) (`vendor/greatest`, added to the build of the tests only, by `vendor/greatest.pbb`). A module lists its test files beside its sources, in `tests` of its `lib.lang.c.mod`, as `src/lib/lib.pbb` does:
```
lib.lang.c.mod {
    src = ["${cwd}/crc.c", "${cwd}/hdlc.c", "${cwd}/sha256.c", "${cwd}/strops.c",];
    tests = ["${cwd}/test/crc_test.c", "${cwd}/test/sha256_test.c",];
}
```

Each test file is a program of its own with a `main()`, compiled and linked with every object of the target `test` (`builddef/targets.pbb`) into `out/test/testcases/<path of the file without .c>`. The target `test` is the native target (arch `native`, variant `test`) without `main()` of the firmware: `src/core/start.pbb` leaves `src/core/main_entry.c` out of it. A test passes when it exits with 0.

Each test has a time limit of 300 s (`builddef/lib/testlimit/`, set in `builddef/build.pbb`). A test that hangs is killed with SIGKILL and fails with `killed by signal KILL`. To debug a test, run its program in `out/test/testcases/` itself.

Each test runs once, in a build step of its own (`builddef/lib/testrun/`), which writes exit status, time and output to `out/test/results/`. ninja runs as many tests at a time as it has jobs, beside the other steps; `ninja -j6` limits both. A test therefore has to pass on a busy computer, and must not share a fixed file or socket name with another test. It runs again when its program or one of its `deps` changes, and in every build until it has passed. To repeat a passed test, delete its file in `out/test/results/`.

`ninja test` builds and runs the tests and writes the report to `test_report.log` in the root of the repository; the output of a failed test is in the report. The report is written also when tests fail, so `ninja` succeeds; `./build.sh` prints the report and exits with 1 when it holds a `FAIL`. The default build includes the report.

The target `requirements`, and with it `site`, builds and runs the tests as well: the [verification summary](../design/format.md#test-report) uses the same results.

The Python tests of the generators and tools (`builddef/lib/*/*_tests.py`, `tools/*_tests.py`) are programs of the report as well, listed in `builddef/tests.pbb` as `pytest { tests; pythonpath; deps; }` (`builddef/lib/pytest/`). `pytest.sh` wraps each file as an executable that runs it with `python3` and the given `PYTHONPATH`; it passes with exit code 0. The tests use `unittest`, no `pytest` package is needed. Python 3.11 or later is required (`tomllib`). A change to a `deps` file runs the test again.

### Tests on a board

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

The result goes to `board_results/<board>/<program>`, in place of the one before. git ignores the directory, and a file from another computer can be copied there. The next `./build.sh` takes each result for its own commit into the [report of the requirements](../design/format.md#test-report). `builddef/board_tests.pbb` lists each test with the firmware images that it has to pass with, one for each board. Without a result, the report shows its requirements as "not tested".

#### All boards in one run

`tools/board_suite.py` runs all tests of `builddef/board_tests.pbb`, on all boards side by side:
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

### Git commit

The language `commit` (`builddef/lib/commit/`) writes the git commit of the work tree into the firmware, see [Device identity and load status](identity.md). `configure.sh` reads the commit (`tools/commit.sh`) and passes it to pb as the string argument `-A commit=<commit>`; the build itself reads no git state. A bare `ninja` keeps the commit of the last configure, and `./build.sh` configures each time.

To build a deployment and flash it, the program and the internal disk in one write:
```
./tools/deploy.sh deployments/nucleo-f722ze
```

An STM32 is flashed over an ST-LINK with OpenOCD, by `tools/flash_stm32.py`. `ST_SERIAL=<serial of the ST-LINK>` selects the board when several are connected; without it, OpenOCD takes the first ST-LINK it finds. Other USB devices of ST, such as a board in the STM32 boot loader, are not opened. The script erases only the sectors that the image writes, and stops before the first write when the chip does not match the target of the deployment (`[chip error]: Invalid chip for target`). It waits 2 s between the reset and the erase, because the USB port of the board leaves the bus in that time.

An nRF52840 is flashed over a J-Link with OpenOCD, by `tools/flash_nrf52.py`. `PROBE_SERIAL=<serial of the J-Link>` selects the board when several are connected:
```
PROBE_SERIAL=<serial> ./tools/deploy.sh deployments/nrf52840-dk
```

The script erases only the pages that the image writes, and leaves the UICR as it is. If the watchdog of the firmware runs, the script also erases the first page and resets the chip by its pin, as nothing else stops the watchdog. If the J-Link has no connection to that pin, it ends with `[watchdog error]`: press reset, and start it again. It stops before any access to the memory of a chip with access port protection (`[protection error]: Protected chip`). Such a chip opens only with an erase of the whole flash and the UICR, which the script does not do.

`tools/deploy.sh` refuses the RP2350, which has not run on hardware and takes UF2 files over USB: see [Raspberry Pi Pico 2](pico2.md#flashing).

### Board check

`tools/nfcp_check.py` is a host-side smoke test of a flashed board over its NFCP USB CDC port. It compares the identity, the config digest, the files of `/int` and the parameters with the deployment, sets `test_kp` and back, repeats the request that opens a session, streams from the first monitor, if the deployment has a `monitor` line, and runs the simulation for 1 s, if it has a `sch_sim` line:
```
python3 -I tools/nfcp_check.py --port /dev/serial/by-id/usb-NodeFlight_nodeflight-stm32f722xe_*-if00 \
    --deployment deployments/nucleo-f722ze
```

`--port` also takes the Unix socket of a process of the [native target](#native-target), or a serial adapter on a UART of the device, with its baud rate in `--baud`.

`--ext <dir>` maps `/ext/<path>` to `<dir>/<path>`, as `config_digest.py --ext` does, and compares each file below `<dir>` with the card by CRC-32. Without it, or with a file missing in `<dir>`, a deployment that includes `/ext/nf/main.nfnet` is expected to stop outside a stage at that file, line 0 (load state 2): the state of a card without its configuration. With every file present the expected state is complete. `<dir>` is a local copy of the files of the card, kept outside the repository:
```
python3 -I tools/nfcp_check.py --port /dev/serial/by-id/usb-NodeFlight_nodeflight-stm32f722xe_*-if00 \
    --deployment deployments/nucleo-f722ze --ext <card-dir>
```

`--ext-write` adds a write, read back and checksum of a 20 KB file below `/ext/nfcheck/` on an SD card, and repeats `MKDIR`, `RENAME` and `REMOVE` requests there; `--reset` ends with `MGMT RESET` and waits for the port, which stays with `--baud`. The deployment must hold `var test_kp` and an unblocked `nfcp_lock`, as the deployments `nucleo-*`, `nrf52840-dk` and `native-sim` do. The tool needs mtools for `out/<name>/l1conf.img` and prints `ok` or `FAIL` per check; it exits with 1 on a failure. `--selftest` checks the framing and the digest against the examples of the [NFCP specification](nfcp-specification.md).

`--monitor <schedule>[/<n>] <output>...` streams the outputs from a free monitor for `--seconds` (default 5), instead of the checks, and needs no `--deployment`. `/<n>` samples every n-th run. An output is `<instance>.<output>` or `@<var>`. It reports the rates of frames, samples and bytes, the mean and the largest time between samples, and the samples lost in the device and on the link:
```
python3 -I tools/nfcp_check.py --port /dev/serial/by-id/usb-NodeFlight_nodeflight-stm32f722xe_*-if00 \
    --monitor fast gyro.gyro_x gyro.gyro_y @test_kp
```

`tools/nfcp_put.py` writes one local file to the device over NFCP `FILE` and verifies it by CRC-32. It creates missing parent directories:
```
python3 -I tools/nfcp_put.py --port /dev/serial/by-id/usb-NodeFlight_nodeflight-stm32f722xe_*-if00 \
    <card-dir>/nf/main.nfnet /ext/nf/main.nfnet
```

The device loads the file at the next start: reset it with `nfcp_check.py --reset`.

### Reference setup for the load

`applications/reference_load/` is an application for load measurements: a control loop at 8 kHz and 2 kHz from general nodes. It makes its own signals and needs no wiring.

| File | Content |
| ---- | ------- |
| `reference.nfnet` | The two schedules and their nodes. A change of it changes what a measurement means |
| `around.nfnet` | The load beside them: a recording while the parameter `ref_record` is true, and 4000 log lines per second |
| `nucleo-f746zg.nfnet` | `/ext/nf/main.nfnet` for the deployment of the same name: the timer, and the two files above |

`tools/board/processor_load_tests.py` measures it in about 2 minutes, see [Tests on a board](#tests-on-a-board): alone, with live values, a recording, a file transfer and a full log beside it, with a reported fault in each run, and beside a task of lower priority that never pauses. It prints the runs, the largest period and the largest execution time of each schedule. It needs a card and the firmware `nucleo-f746zg-load` of the driver tests, which loads `/ext/nf/load.nfnet` in place of `main.nfnet`. The test writes about 2 MB to the card, and leaves `main.nfnet` as it is.

`tools/board/interval_host_tests.py` measures the jitter of its 8 kHz schedule in about 2 minutes: the shortest and the longest time between two runs, at the place of a motor output. It needs the firmware `nucleo-f746zg-interval`, which has the setup in `/int`, and writes nothing to the card. `tools/board/interval_card_tests.py` does the same beside a recording of 10 s, which it removes again.

To run the setup by hand, write the files to `/ext/nf/` of the board with `tools/nfcp_put.py` and reset the board. NFCP `STATE GET_SCHEDULE` and the log give the same figures.

### Test of the gates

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

## Native target

The target `native` builds NodeFlight as a program of the build machine, on the POSIX port of FreeRTOS. It has no hardware peripherals; the serial port `host_stdio` is the standard output of the process.

The program writes the log to the standard output, without a `stdout` module. A netlist with a `stdout` module on `host_stdio` gets each line twice.

A failed check in the code ends the program with the signal `SIGABRT` and one line on the standard error, such as `[assert error]: src/core/scheduler.c:120`. The last lines of the log can be missing then.

To build and run it, with the internal disk of the deployment `deployments/native`:
```
./tools/run_native.sh
```

The program reads the image of the internal disk from the file named by the environment variable `NODEFLIGHT_L1CONF`, at most the size of the region in `src/target/native/native.ld`; `run_native.sh` gives it `out/native/l1conf.img`, or with `-d <name>` the image of another deployment of the target.

`deployments/native-sim` is a simulation: see [Simulation](simulation.md) for its batch mode, and for the interactive mode on the Unix socket that the serial port `host_socket` provides.
