# NodeFlight compilation and installation

How to build the firmware and its documentation from the source. [Flashing](flashing.md) writes the result to a board, and the [native target](native_target.md) runs on the computer without a board.

The build runs on GNU/Linux on x86_64.

## Programs

| Program | Needed for |
| ------- | ---------- |
| `git` | The source, with its submodules |
| `curl`, and `tar` with xz support | The download of the toolchain in `configure.sh` |
| `pb`, the [Lead Build System](https://github.com/lead-build/lead-build) | Generates `build.ninja` |
| `ninja` | Build |
| `python3`, version 3.11 or later | Generators and tests |
| `gcc` | The [native target](native_target.md) and the unit tests |
| `mtools` | `mformat` and `mcopy`, for the images of the internal disk |
| `openocd`, version 0.12 or later | Only to [flash](flashing.md) a board over a debug probe |
| `arm-none-eabi-gdb` | Optional, debugger |

The Arm targets, which are STM32, nRF52 and RP2350, are built with the [Arm Toolchain for Embedded](https://github.com/arm/arm-toolchain) (ATfE). It needs no installation: `configure.sh` downloads the version set in `tools/atfe.sh` to `assets/`.

## Build

1. Check out the submodules:

    ```
    git submodule update --init
    ```

    The command is not recursive. `vendor/pico-sdk` supplies only headers, so its own submodules are not needed.

2. Build all targets and the programs for the [tests on a board](implementation/board_tests.md), and run the [tests](implementation/tests.md):

    ```
    ./build.sh
    ```

    It exits with 1 when a part does not build or a test fails.

After that, single parts build faster:

| Command | Builds |
| ------- | ------ |
| `./configure.sh` | `build.ninja` and `compile_commands.json`. Needed again after a change of a `.pbb` file, and after a commit for the [commit in the firmware](#commit-in-the-firmware) |
| `ninja` | Everything that has changed, with the test report |
| `ninja stm32f722xe` | One target |
| `ninja test` | The tests and their report |
| `ninja docs` | The [documentation](#documentation) |
| `ninja requirements` | The [report of the requirements](#report-of-the-requirements) |

### Commit in the firmware

The firmware holds the git commit of the work tree, see [Git commit](identity.md#git-commit). `configure.sh` reads it (`tools/commit.sh`), and the build itself reads no git state. A bare `ninja` therefore keeps the commit of the last `./configure.sh`; `./build.sh` and `tools/deploy.sh` configure each time.

## Output

| Path | Content |
| ---- | ------- |
| `out/<target>/nodeflight.elf`, `.bin`, `.hex` | Firmware of a chip |
| `out/<target>/nodeflight.uf2` | The same as a [UF2](https://github.com/microsoft/uf2) file, for a target with a UF2 family ID (`outfmt.uf2_family` in `builddef/targets.pbb`) |
| `out/<target>/modules/` | [Descriptions](module_description_format.md) of the modules in the target, one `.nfmod` file per C file, and `units.nfunits`, the quantities that they name |
| `out/native/nodeflight` | Program of the [native target](native_target.md) |
| `out/<deployment>/` | Images of a board with its configuration, see [Deployments](deployments.md#output) |
| `out/docs/`, `out/site/` | [Documentation](#documentation) |
| `out/requirements/` | [Report of the requirements](#report-of-the-requirements) |
| `test_report.log` | [Test report](implementation/tests.md#report) |
| `build/<target>/` | Objects and generated sources |

## Documentation

`ninja docs` writes the documentation to `out/docs/`: the files of `docs/`, completed by the units, the [module list](module_descriptions.md) and a chapter for each module type. [Module reference](module_description_format.md#module-reference) describes the generator. A file of `docs/` that `docs/docs.pbb` does not list fails the build.

### Documentation site

The site has the same pages with a menu, a search and drawn diagrams, and the documents of `design/` with the [report](../design/format.md#tools). A table shows each requirement and design, with its state and the results of its tests. `tools/docs/install.sh` downloads the programs for it once, ProperDocs and Mermaid, into `assets/docs/`, with fixed versions. Without them, the build has no target `site`.

```
tools/docs/install.sh
./configure.sh
ninja site
```

Open `out/site/index.html`. The site shows the results of `out/requirements/`, so the build runs the tests as for the [report](#report-of-the-requirements). A warning, such as a dead link, fails the build. `properdocs.yml` holds the menu, and a new file in `docs/` or `design/` needs a line there.

## Report of the requirements

The report shows which requirements of `design/` are verified, and the tree how they fit together. With the submodules checked out:

```
./configure.sh
ninja requirements
```

| Page | Content |
| ---- | ------- |
| `out/requirements/report.html` | State of each requirement, its tests, and what is missing |
| `out/requirements/tree.html` | Requirements on the system, the design decisions that meet them, and the requirements below |

Both open in a browser from the file, without a server or a network. The report needs the result of every test, so the first run builds nearly everything: about 3 minutes with 6 jobs. `ninja` and `./build.sh` write the pages as well.

The pages name the commit of the last `./configure.sh`. Results of [tests on a board](implementation/board_tests.md) count only for exactly this commit, from `board_results/`. Without them, the build succeeds, and a requirement that lacks only such a result "waits for a board".

The [scenarios](implementation/tests.md#scenarios) need `tools/scenarios/install.sh` once before `./configure.sh`. Without it, they are "not run".

[Format of requirements and designs](../design/format.md#tools) describes the states and the tools.

## Build on GitHub

The workflow `.github/workflows/ci.yml` runs `./build.sh` on `ubuntu-24.04` for every push to `main` and every pull request.

| Change | Needs |
| ------ | ----- |
| New submodule that the build uses | A line in the list of the step `Check out submodules`, which fetches only the submodules of the built targets |
| Other version of `pb` | `PB_VERSION` and `PB_SHA256` |
| Other version of ATfE | Nothing: the cached archive is stored under the hash of `tools/atfe.sh` |

A failed run keeps `test_report.log`, if written, as the artifact `test-report`.
