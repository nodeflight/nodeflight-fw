# Raspberry Pi Pico 2

The deployment `pico2` runs NodeFlight on the Raspberry Pi Pico 2: target `rp2350a_4m`, an RP2350A with 4 MB of external flash. It builds and has not run on hardware. The [board test](#board-test) below is the first run.

## Pins

| Function                 | GPIO                              | Header pin     | Set up in         |
| ------------------------ | --------------------------------- | -------------- | ----------------- |
| Log, UART0 TX            | GP0                               | 1              | `boot.nfnet`      |
| SD card on SPI0          | GP16 MISO, GP17 CS, GP18 SCK, GP19 MOSI | 21, 22, 24, 25 | `boot.nfnet` |
| LED on the board         | GP25                              | none           | `boot.nfnet`      |
| UART1                    | GP4 TX, GP5 RX                    | 6, 7           | `defaults.nfnet`  |
| PWM outputs 1 to 4       | GP10, GP11, GP12, GP13            | 14 to 17       | `defaults.nfnet`  |
| 3.3 V out, ground        | none                              | 36; 3, 38 and others | none        |

The start needs no SD card: without one, the load ends at `/ext/nf/main.nfnet`, and the log, NFCP and the disks over USB keep running. The LED blinks at 1 Hz from the end of the stage `boot`, without a card and without a host: it shows that the configuration is read and that the schedules run. Its timer is PWM slice 0, so `pwm0_a` and `pwm0_b` are taken.

GPIO23 controls the regulator of the board and GPIO24 senses the USB voltage: leave both unused.

The signals are 3.3 V.

### Pull-downs on revision A2

A chip marked `RP2350A0A2` is revision A2. Its internal pull-down does not pull a pin low while the input is enabled: the pin can stay near 2.2 V (RP2350 datasheet, erratum RP2350-E9). Connect an external pull-down of 8.2 kOhm or less where an input needs one. The firmware logs `[gpio warning]: No pull-down on A2, needs external 8.2 kOhm` when a module asks for the internal one, such as `gpio_in` with `down`. Pull-ups work, such as that of the SD card data pin.

## Flashing

The chip has a boot loader in ROM that takes UF2 files over USB. It needs no debug probe and no tool on the host.

1. Build with `./build.sh`.
2. Hold the button BOOTSEL and connect USB, then release the button. A USB drive named `RP2350` appears.
3. Copy one file to the drive:
    - `out/pico2/flash.uf2`: the program and the internal disk `/int`. Use it the first time, and after a change of `deployments/pico2/` or of a module description.
    - `out/rp2350a_4m/nodeflight.uf2`: the program only. `/int` keeps its content.
4. The board restarts by itself, and the drive disappears.

If the drive stays, or the board does not start, copy the file again: on revision A2 the boot loader can lose USB transfers (erratum RP2350-E12).

To enter the boot loader again, repeat step 2. With USB connected, hold BOOTSEL and connect RUN (header pin 30) to ground for a moment instead. The boot loader is in ROM and starts whatever the flash holds, so a faulty program does not lock the board.

`tools/deploy.sh` does not cover this board.

### No writes to OTP

**Never write the OTP memory of the chip.** An OTP bit that is set cannot be cleared, and some of them stop the chip from starting or from entering the boot loader for good. The steps above write the flash only, and the firmware only reads the OTP, for the chip ID. Do not use the commands `otp`, `seal` and `encrypt` of `picotool`, and copy no UF2 file from another source to a board that is to be kept.

## Board test

Equipment: a USB cable with data lines, and a USB serial adapter for 3.3 V that supports 1 Mbaud. An SD card with a 3.3 V socket for steps 7 to 11, a resistor of 8.2 kOhm for step 8, and an oscilloscope or logic analyzer for steps 9 and 10. Connect wires with the power off.

`<port>` is `/dev/serial/by-id/usb-NodeFlight_nodeflight-rp2350a_4m_*-if00`. Do the steps in order: each depends on the ones before it.

1. **Revision.** Read the marking of the chip. `A2` at the end means the limits above.
2. **Flashing.** Connect USB only, and copy `flash.uf2`. Expected: the drive appears, takes the file and disappears, and does not come back by itself. The LED blinks at 1 Hz. If the drive comes back, the boot loader has found no valid image.
3. **Start and clocks.** Connect GP0 to RX of the adapter and ground to ground, and run `tio -b 1000000 /dev/ttyUSB0`. Expected after a reset: a readable log with `loaded stage: boot`. It shows the start, the crystal, the PLLs and the transmitter of UART0. The LED on for 0.5 s and off for 0.5 s confirms the system clock without the adapter. Unreadable text points to a wrong clock, no text to a stop before the log.
4. **Time and reset.** Compare 60 s of log timestamps with a clock: within 0.1 s. Reset with `python3 -I tools/nfcp_check.py --port <port> --deployment deployments/pico2 --reset` once step 6 passes. Expected: the port returns with the same serial number.
5. **Internal disk.** Expected in the log without a card: `loaded stage: boot`, one `[config error]` for `/ext/nf/main.nfnet:0`, `WARNING: DEGRADED, stop outside a stage` and `load: degraded, stop /ext/nf/main.nfnet:0: <reason>`. No other `[config error]`.
6. **USB.** Expected on the host: two serial ports. Run `python3 -I tools/nfcp_check.py --port <port> --deployment deployments/pico2`: the last line is `PASSED`. The port ending in `-if02` shows the log. Disconnect and connect USB: both ports return.
7. **SD card.** Wire the card with the power off: MISO GP16, CS GP17, SCK GP18, MOSI GP19, 3.3 V from header pin 36, ground. Run `nfcp_check.py` with `--ext-write`. Expected: write, read back and checksum are `ok`. Repeat with `dma_none dma_none` in the `per sdcard_spi` line of `boot.nfnet`, built and flashed again, for the transfer by interrupt.
8. **GPIO.** Connect 8.2 kOhm from GP15 (header pin 20) to ground. Copy the two files [below](#test-configuration) to the card with `tools/nfcp_put.py` and reset. Read the inputs with `python3 -I tools/nfcp_check.py --port <port> --monitor test/100 test_up.out test_ext.out --seconds 2`, which ends with the last value of each. Move the wires of GP14 and GP15 with the board powered: a reset hides the erratum. Expected:

    | Wire                            | `test_up.out`, pull-up | `test_ext.out`, external pull-down |
    | ------------------------------- | ---------------------- | ---------------------------------- |
    | none                            | true                   | false                              |
    | GP14 to ground                  | false                  | false                              |
    | GP15 to 3.3 V                   | true                   | true                               |
    | both removed                    | true                   | false                              |

    `test_ext.out` that stays true in the last row is erratum RP2350-E9: check the resistor. Then connect GP22 (header pin 29) to GP15: `test_ext.out` changes twice per second. The edge interrupt stays untested: only `motion_mpu6000` and `motion_mpu6500` use it.
9. **UART1.** With the configuration of step 8, connect GP4 to RX and GP5 to TX of the adapter, and run the two commands below the files. Expected: `PASSED` over UART1. Then lift the wire of GP5: the firmware keeps running, and the USB port still answers.
10. **PWM and schedule.** With the configuration of step 8, measure GP10. Expected: a period of 20 ms and pulses that move between 1 ms and 2 ms once per second, without a short or missing pulse. GP11 shares the slice and shows the same signal. Stream `python3 -I tools/nfcp_check.py --port <port> --monitor test test_time.out`: 1000 samples per second. Repeat with 8000 in the `sch_timer` line.
11. **Load.** Let all of the above run for an hour, with the monitor and repeated checks with `--ext-write --ext <card-dir>`. Expected: no restart, no error in the log, and stack margins, the column `free` of the task list in the log, that settle and stay above zero.

### Test configuration

`/ext/nf/main.nfnet`:

```
inc /int/defaults.nfnet
inc /ext/nf/test.nfnet
```

`/ext/nf/test.nfnet`:

```
begin test 0.1

# NFCP on UART1, 230400 baud
mod - nfcp uart_ext @nfcp_lock

# A schedule at 1 kHz from a PWM slice without a pin
per test_timer pwm7_a pin_none
sch test 4
mod - sch_timer test_timer test 1000

# A sine wave of 1 Hz on two servo outputs, for the oscilloscope
var test_rate float 6.2831853 0 100
mod test_phase int_wrap_f test @test_rate 0 6.2831853
mod test_wave sin_f test test_phase.out
mod test_time time_diff_f test
mod - servo pwm_out1 test test_wave.out
mod - servo pwm_out2 test test_wave.out

# The sign of the sine wave on GP22, inputs on GP14 and GP15
per test_out gpio_22 pin_22
per test_in_up gpio_14 pin_14
per test_in_ext gpio_15 pin_15
mod test_square threshold_f test test_wave.out 0 0.1
mod - gpio_out test_out test test_square.out false
mod test_up gpio_in test_in_up test up false
mod test_ext gpio_in test_in_ext test none false

end test
```

`nfcp_check.py` sets no baud rate for a serial adapter other than 115200, so `socat` opens the adapter and gives it a Unix socket. `<card-dir>` is the local copy of the files of the card:

```
socat UNIX-LISTEN:/tmp/nodeflight-uart,fork OPEN:/dev/ttyUSB0,raw,echo=0,b230400
python3 -I tools/nfcp_check.py --port /tmp/nodeflight-uart --deployment deployments/pico2 --ext <card-dir>
```

### Left for the OpenFC Lite

The target `rp2354b` and the deployment `openfc-lite` build and have not run on hardware. The Pico 2 has the same core, clocks, USB, UART, SPI, DMA and PWM. The following of the deployment `openfc-lite` stays untested:

- The target `rp2354b`: its internal flash and the map of 2 MB.
- Pins 30 to 47, whose registers differ from those of pins 0 to 29: the motor outputs on GPIO30 and 31, and the SD card on GPIO42 to 46.
- PWM slices 8 to 11 and SPI1.
- UART1 on GPIO21 and 22, function 11 of the pins.
