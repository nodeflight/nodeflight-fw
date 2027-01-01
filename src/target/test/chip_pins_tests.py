#!/usr/bin/env python3
# NodeFlight - platform for embedded control systems
# Copyright (C) Max Sikström
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

"""
Checks the pins in the descriptions of the chips against the data sheets: those of the largest packages of each chip,
and no other. The firmware finds a pin by its name in the tables of the chip, so a configuration with any other pin is
an error (config_test_reject of src/core/test/config_test.c).

Run with:
    python3 -I src/target/test/chip_pins_tests.py
"""

import glob
import os
import sys
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
TARGETS = os.path.join(REPO, "src", "target")
sys.path.insert(0, os.path.join(REPO, "builddef", "lib", "hwdesc"))
import hwdesc  # noqa: E402

STM32F4 = "stm32f/f4/stm32f4xx.nfchip"
STM32F7 = "stm32f/f7/stm32f7xx.nfchip"
RP2350 = "rp2350/rp2350.nfchip"


def ports(full: str, **limited: int) -> list:
    """Returns the pins of the ports in `full` with 16 pins each, and of the others the number given."""
    sizes = {**dict.fromkeys(full, 16), **limited}
    return [f"{port}{pin:02}" for port, size in sorted(sizes.items()) for pin in range(size)]


# The file of each chip, and its pins
CHIPS = {
    # DS8626 rev 12, table 7, pages 49-61: PI0 and PI1 of the WLCSP90 package, the others of the LQFP144 package
    "stm32f405xg": (STM32F4, ports("abcdefg", h=2, i=2)),
    # DS10314 rev 8, table 8, from page 39
    "stm32f411xe": (STM32F4, ports("abcde", h=2)),
    # DS10693 rev 11, table 10, from page 45
    "stm32f446xe": (STM32F4, ports("abcdefg", h=2)),
    # DS11853 rev 10, table 10, from page 61
    "stm32f722xe": (STM32F7, ports("abcdefgh", i=12)),
    # DS10916 rev 5, table 10, from page 55, with PI12 to PI15 of the STM32F745Bx and STM32F745Nx (table 2, page 16)
    "stm32f745xg": (STM32F7, ports("abcdefghi")),
    "stm32f746xg": (STM32F7, ports("abcdefghij", k=8)),
    # DS11532 rev 9, table 11, up to page 82
    "stm32f765xi": (STM32F7, ports("abcdefghij", k=8)),
    # nRF52840 Product Specification v1.7, 7.1.1
    "nrf52840": ("nrf52/nrf52.nfchip", [f"0_{n:02}" for n in range(32)] + [f"1_{n:02}" for n in range(16)]),
    # RP2350 datasheet, table 1, page 13: 48 GPIO in the QFN-80 package, 30 in the QFN-60 package
    "rp2354b": (RP2350, [f"{n:02}" for n in range(48)]),
    "rp2350a_4m": (RP2350, [f"{n:02}" for n in range(30)]),
}


def load(name: str) -> hwdesc.Hardware:
    path = os.path.join(TARGETS, CHIPS[name][0])
    platform = os.path.join(TARGETS, CHIPS[name][0].split("/")[0])
    types = hwdesc.load_types(
        glob.glob(os.path.join(platform, "peripheral", "*.nfperiph"))
        + [os.path.join(REPO, "src", "management", "usb", "usb_vcp.nfperiph")],
        [os.path.join(REPO, "src")],
    )
    with open(path, encoding="utf-8") as f:
        return hwdesc.parse_hardware(path, f.read(), name, types)


class TestPins(unittest.TestCase):
    def test_pins(self):
        for name, (_, pins) in CHIPS.items():
            with self.subTest(chip=name):
                hardware = load(name)
                found = [r.name for r in hardware.resources if r.kind == "pin"]
                self.assertEqual(found, [f"pin_{p}" for p in pins] + ["pin_none"])
                # An instance of each pin, and the options of the other peripherals only on these pins
                self.assertEqual(sorted(i.tag for i in hardware.instances if i.ptype == "gpio"),
                                 sorted(f"gpio_{p}" for p in pins))
                options = {o.resource for i in hardware.instances for o in i.options if o.resource.startswith("pin_")}
                self.assertLessEqual(options, set(found))

    def test_every_chip(self):
        """Each chip of the targets has its pins here."""
        found = set()
        for path in glob.glob(os.path.join(TARGETS, "**", "*.nfchip"), recursive=True):
            with open(path, encoding="utf-8") as f:
                found |= {line.split()[1] for line in f if line.startswith("chip ")}
        self.assertEqual(found - {"native"}, set(CHIPS))


if __name__ == "__main__":
    unittest.main()
