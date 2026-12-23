# NodeFlight compilation and installation

Recommened using a GNU/linux based system or MacOS. No support given for installing software. The software is well documented on the internet.

Following programs are required:
- `curl` and `tar` with xz support - `configure.sh` downloads the [Arm Toolchain for Embedded](https://github.com/arm/arm-toolchain) (ATfE) with them
- `pb` - [Lead Build System](https://github.com/lead-build/lead-build), generates `build.ninja`
- `ninja`
- `gcc` - for the native target, which runs on the build machine (Linux)
- `mtools` - `mformat` and `mcopy`, for the images of the internal disk

Following programs are recommedned:
- `arm-none-eabi-gdb` - debugger, not part of ATfE

ATfE builds the firmware of the STM32 targets. `configure.sh` downloads the version set in `tools/atfe.sh` to `assets/`, as the build for Linux on x86_64.

For loading to a devboard, use an ARM programmer of choice. For ST-link, install:
- `stlink` - programmer and debugger interface

For a more generic programmer, [Segger J-Link](https://www.segger.com/jlink/) is recommended, with options for non-profit use.

The build uses lead-lib as a git submodule. Check out the submodules first:
```
git submodule update --init
```

To configure and compile all targets (generates `build.ninja` and `compile_commands.json`, then runs ninja):
```
./build.sh
```

After configuring once with `./configure.sh`, compile with `ninja`. To compile a given target only:
```
ninja stm32f722xe
```

The firmware of each target is written to `out/<target>/`: `nodeflight.elf`, and its images `nodeflight.bin` and `nodeflight.hex`. For the native target, it is the program `out/native/nodeflight`. Objects are in `build/<target>/`.

`out/<target>/modules/` holds the descriptions of the modules that the target contains, one `.kdl` file per module C file. The build checks each against the `MD_DECL` declarations that the native program prints with `out/native/nodeflight --modules`, and fails on a mismatch; the native target is built first for this. See [Module descriptions](module_descriptions.md).

### Deployments

A deployment is a directory `deployments/<name>/` with the configuration of one board, `boot.cfg` and the files it includes. `<name>.pbb` in it names the target of `builddef/targets.pbb` that the deployment runs and the files that go to its internal disk (`/int`); `deployments/deployments.pbb` lists the deployments. A new file in the directory is on the disk only once it is listed in `<name>.pbb`.

The default build writes to `out/<name>/`:
- `l1conf.img`: the image of the internal disk, a FAT file system labelled `NFL1CONF` with the listed files, and the directory `modules` with the module descriptions of the target. Its size is the region `__l1conf_start` to `__l1conf_end` of the ELF file of the target, as set by the linker script of the target.
- `flash.hex`, for an STM32 target: the program, and the image at the start of that region.

The language `l1conf` (`builddef/lib/l1conf/`) makes both. Editing a listed file or a module description rebuilds them.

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

`inc` lists the directories of the generated headers, `src` the TOML files. The header is written to the build directory of the target (`build/<target>/nodeflight/<path of the TOML file, .toml replaced by .h>`) and is included as `#include "foo.h"` from the C files of the module. Touching the TOML file or `structpack.py` regenerates the header and recompiles the C files that include it.

To run the tests of the generator:
```
python3 builddef/lib/structpack/structpack_tests.py
```

### Module descriptions

A module C file has a description `<file>.kdl` beside it, registered in the `.pbb` of the module with `lib.lang.moddesc.mod` (`builddef/lib/moddesc/`). The format, the check and the registration are in [Module descriptions](module_descriptions.md). To run the tests of the parser and the check:
```
python3 builddef/lib/moddesc/moddesc_tests.py
```

### C tests

A C test is a program of its own, with a `main`, built from its sources only and run by the native build; it passes when it exits with 0. The language `ctest` (`builddef/lib/ctest/`) builds `out/native/tests/<name>` and writes `out/native/tests/<name>.ok` when it passes, so a failing test fails the build. A `.pbb` registers a test gated on the native target, as `src/lib/lib.pbb` does for `src/lib/test/sha256_test.c`:
```
lib.gate (|self| self.config.arch == "native") (lib.lang.ctest.mod {
    name = "sha256_test";
    src = ["${cwd}/test/sha256_test.c", "${cwd}/sha256.c",];
})
```

### Git commit

The language `gitcommit` (`builddef/lib/gitcommit/`) writes the git commit of the work tree into the firmware, see [Device identity and load status](identity.md). Its generator runs on every build, so `ninja` never reports `no work to do`; it compiles and links again only when the commit or the dirty state changes.

To build a deployment and flash it using st-link, the program and the internal disk in one write:
```
./tools/deploy.sh deployments/nucleo-f722ze
```

`ST_SERIAL=<serial of the ST-LINK>` selects the board when several are connected.

## Native target

The target `native` builds NodeFlight as a program of the build machine, on the POSIX port of FreeRTOS. It has no hardware peripherals; the serial port `host_stdio` is the standard output of the process.

To build and run it, with the internal disk of the deployment `deployments/native`:
```
./tools/run_native.sh
```

The program reads the image of the internal disk from the file named by the environment variable `NODEFLIGHT_L1CONF`, at most the size of the region in `src/platform/native/native.ld`; `run_native.sh` gives it `out/native/l1conf.img`.

`out/native/nodeflight --modules` prints the module declarations of the build and exits, for the check of the module descriptions.
