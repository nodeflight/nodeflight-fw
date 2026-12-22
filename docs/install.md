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

To flash, using st-link:
```
st-flash --reset --format ihex write out/stm32f722xe/nodeflight.hex
```

Loading a layer1 config: (currently hardcoded for stm32f722ze memory map, for layer1 config, see below)
```
./tools/flash_config.sh config_int.dmg
```

## Native target

The target `native` builds NodeFlight as a program of the build machine, on the POSIX port of FreeRTOS. It has no hardware peripherals; the serial port `host_stdio` is the standard output of the process.

To build and run it, with the internal disk made from `deployments/native`:
```
./tools/run_native.sh
```

The program reads the image of the internal disk from the file named by the environment variable `NODEFLIGHT_L1CONF`, at most 128 KiB, as made by `tools/dir2exfat.sh`.
