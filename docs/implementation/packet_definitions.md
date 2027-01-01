# Packet definitions

A packet definition is a TOML file beside the C sources of a module. The build generates a C header from it, with the codec of each packet. The docstring of `builddef/lib/structpack/structpack.py` has the syntax.

A module registers the file in its `.pbb` file, merged with the `lib.lang.c.mod` of the module:

```
lib.merge [
    lib.lang.c.mod { src = ["${cwd}/foo.c"]; },
    lib.lang.sp.mod {
        inc = ["${cwd}"];
        src = ["${cwd}/foo.toml"];
    },
]
```

| Field | Content |
| ----- | ------- |
| `src` | TOML files |
| `inc` | Directories of the generated headers, for the include path |

The C files of the module include the header as `#include "foo.h"`. It is in the build directory of the target, `build/<target>/nodeflight/<path of the TOML file>`, with the ending `.h`.

A change of the TOML file or of `structpack.py` generates the header again. The generator writes it only when its content changes, so only the C files that include a changed header compile again. Every compile waits for the stamp `headers.stamp`, which is built after all headers.
