# Rules for shared code

The chips and a computer run the same source: `src/core`, `src/lib`, `src/integration`, `src/fundamentals`, `src/common` and `src/management`. These rules keep its results the same on all of them, except for the [last digits of decimals](../system/time.md#simulated-time).

| Rule | Checked by |
| ---- | ---------- |
| An integer in a structure, a file or a packet has a fixed size, such as `uint32_t`. `int` is for local values and return codes, `size_t` for sizes in memory | Script for structures. The build stops if `int` does not have 32 bits |
| A file or a packet is written value by value in a stated byte order, never as a structure or through a pointer to one | Script for packed structures and bit fields. The rest by reading |
| All targets are little-endian. Only `src/management/usb` depends on it | The build stops on another target. The rest by reading |
| No `double` | Script |
| From the mathematical functions of the C library, only `sqrtf`, `fabsf`, `fmodf` and `ceilf`, which are exact. `sinf` only in `trigonometry.c`, `tanf` only in `filter_coef.c` | Script |
| A decimal becomes an integer only after a check of its range and for NaN | [Run with checks](#undefined-behaviour) |
| Only `rtos.h`, `kernel_object.h` and `src/management/usb` depend on the processor | Script |
| A test compares the result of a calculation with a tolerance, unless the value is exact by design | Reading |

The script is `tools/structure_tests.py`. It runs with the other tests of the build.

## Decimals in files and packets

No value is stored or sent as it is in memory. Decimals use the 4 bytes of IEEE 754 binary32, in the byte order that the format states.

## Undefined behaviour

C does not define the result of some operations, such as the conversion of a decimal that is too large for the integer. Chips and a computer can then differ. GCC finds these operations while the tests run, with these options added to `common_flags` of the host target in `builddef/targets.pbb`:

```
"-fsanitize=undefined,float-divide-by-zero,float-cast-overflow",
```

Each finding is a line with `runtime error` in the output of the tests. A finding does not fail a test. `device_nodes_test` and `node_steps_test` fail in this run: they limit the instructions of a node, and the checks add instructions.
