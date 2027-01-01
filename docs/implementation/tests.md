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
