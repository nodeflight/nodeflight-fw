# Native target

The target `native` builds NodeFlight as a program for the build machine, on the POSIX port of FreeRTOS. It has no hardware peripherals.

```
./tools/run_native.sh
```

The script builds and runs the program with the internal disk of the deployment `deployments/native`. `-d <name>` selects another deployment of the target:

```
./tools/run_native.sh -d native-sim
```

`deployments/native-sim` is a control loop in simulated time. [Simulation](simulation.md) describes its batch mode, and its interactive mode on the Unix socket of the serial port `host_socket`.

## Internal disk

The environment variable `NODEFLIGHT_L1CONF` names the file with the image of the internal disk, which `run_native.sh` sets. The image is at most as large as its region in `src/target/native/native.ld`.

## Output

| Output | Content |
| ------ | ------- |
| Standard output | The log, without a `stdout` module. The serial port `host_stdio` is the same output, so a `stdout` module on it prints each line twice |
| Standard error | One line for a failed check in the code, such as `[assert error]: src/core/scheduler.c:120`. The signal `SIGABRT` then ends the program, and the last lines of the log can be missing |
