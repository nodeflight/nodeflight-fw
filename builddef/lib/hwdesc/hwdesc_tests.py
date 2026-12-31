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
Tests for hwdesc.py: the validation of hardware descriptions, the selection
of a chip with its variants, the memory maps, and the generated files.

Run with:
    python3 builddef/lib/hwdesc/hwdesc_tests.py
"""

import textwrap
import unittest

import hwdesc
import moddesc

TYPES_KDL = {
    "uart": """
        peripheral uart type=serial {
            doc "Serial."
            arg pin_tx kind=pin {
                doc "TX."
            }
            arg dma_tx kind=dma {
                doc "DMA."
            }
        }
    """,
    "gpio": """
        peripheral gpio type=gpio {
            doc "Pin."
            arg pin kind=pin {
                doc "The pin."
            }
        }
    """,
    "usb_vcp": """
        peripheral usb_vcp type=serial {
            doc "USB."
        }
    """,
}


def types() -> dict:
    out = {}
    for stem, text in TYPES_KDL.items():
        pps = moddesc.parse_peripherals(f"{stem}.nfperiph", "nodeflight-peripherals version=1\n" + textwrap.dedent(text))
        out[stem] = hwdesc.PpType(pps[0], stem, f"drv/{stem}.h")
    return out


FAMILY = """
nodeflight-hardware version=1

family fam memory=host {
    pin name="pin_{unit}{member:02}" {
        units "a" "b" "c" members=16
    }
    dma name="dma_{unit}_{member}" {
        units "1" "2" members=4
    }
    gpio
    uart uart2 USART2 1 {
        pin_tx pin_none
        dma_tx dma_none
        pin_tx pin_a02 af=7
        dma_tx dma_1_3 channel=4
    }
    uart uart1 USART1 0 {
        pin_tx pin_a09 af=7
        pin_tx pin_c01 af=8 complementary=#true
        dma_tx dma_2_0 channel=4
    }
    usb_vcp usb_vcp
}
"""

CHIPS = """
chip small family=fam {
    with pin a b
    with dma 1
    with gpio a
    with uart uart2
}
chip big family=fam {
    with pin a b c
    with dma 1 2
    with gpio a b
    with uart uart1 uart2
    with usb_vcp usb_vcp
}
"""

VARIANTS = """
nodeflight-hardware version=1

family fam memory=host {
    pin name="pin_{unit}{member:02}" {
        units "a" "b" members=16
    }
    dma name="dma_{unit}_{member}" {
        units "1" members=8
    }
    uart uart4 UART4 3 variant=x {
        pin_tx pin_a00 af=8
        dma_tx dma_1_4 channel=4
    }
    uart uart4 UART4 3 variant=y {
        pin_tx pin_b01 af=8
        pin_tx pin_b02 af=8
        dma_tx dma_1_4 channel=4
    }
    uart uart1 USART1 0 {
        pin_tx pin_a09 af=7
        dma_tx dma_1_7 channel=4
    }
}
chip cx family=fam {
    with pin a b
    with dma 1
    with uart uart1 uart4=x
}
chip cy family=fam {
    with pin a b
    with dma 1
    with uart uart4=y
}
"""


def hardware(text: str, chip: str) -> hwdesc.Hardware:
    return hwdesc.parse_hardware("t.nfchip", textwrap.dedent(text), chip, types())


def tags(hw: hwdesc.Hardware) -> list:
    return [i.tag for i in hw.instances]


class Valid(unittest.TestCase):
    def test_resources(self):
        hw = hardware(FAMILY + CHIPS, "small")
        names = [r.name for r in hw.resources]
        self.assertEqual(names[:5], ["dma_1_0", "dma_1_1", "dma_1_2", "dma_1_3", "dma_none"])
        self.assertEqual(names[5], "pin_a00")
        self.assertEqual(names[-1], "pin_none")
        self.assertEqual(len(names), 4 + 1 + 32 + 1)
        none = next(r for r in hw.resources if r.name == "pin_none")
        self.assertEqual(none.c_id, ".num = RS_NUM_NONE, .kind = RS_TYPE_PIN")
        a07 = next(r for r in hw.resources if r.name == "pin_a07")
        self.assertEqual(a07.c_id, ".num = 7, .kind = RS_TYPE_PIN")
        b15 = next(r for r in hw.resources if r.name == "pin_b15")
        self.assertEqual(b15.num, 16 + 15)
        d13 = next(r for r in hw.resources if r.name == "dma_1_3")
        self.assertEqual((d13.kind, d13.num), ("dma", 3))
        self.assertEqual(next(r for r in hw.resources if r.name == "dma_none").num, hwdesc.NUM_NONE)

    def test_kinds(self):
        hw = hardware(FAMILY + CHIPS.replace("with pin a b c", "with pin c a").replace("with gpio a b", "with gpio a"),
                      "big")
        dma, pin = hw.kinds
        self.assertEqual((dma.prefix, dma.kind.sep, dma.kind.digits, [(u.name, u.index, u.num_base, u.members)
                                                                        for u in dma.units]),
                         ("dma", "_", 1, [("1", 0, 0, 4), ("2", 1, 4, 4)]))
        # The units of the chip, in the order of the family, whatever the order of with pin
        self.assertEqual((pin.prefix, pin.kind.sep, pin.kind.digits, [(u.name, u.index, u.num_base, u.members)
                                                                        for u in pin.units]),
                         ("pin", "", 2, [("a", 0, 0, 16), ("c", 2, 32, 16)]))
        # Every unit of the family has its bits, port b too
        self.assertEqual((hw.bit_bases, hw.bits), ([0, 8], 8 + 48))
        self.assertEqual([pin.name(n) for n in (0, 15, 32, 47, hwdesc.NUM_NONE)],
                         ["pin_a00", "pin_a15", "pin_c00", "pin_c15", "pin_none"])
        self.assertEqual([dma.name(n) for n in (0, 7, hwdesc.NUM_NONE)], ["dma_1_0", "dma_2_3", "dma_none"])
        # The order of the CAP class: by kind, the units on the chip, none last; that of the names
        names = [r.name for r in hw.resources]
        self.assertEqual(names, sorted(names))
        self.assertEqual(names[7:10], ["dma_2_3", "dma_none", "pin_a00"])
        self.assertEqual(names[-2:], ["pin_c15", "pin_none"])

    def test_numbers(self):
        # A port or controller that the chip leaves out keeps its numbers: the position in the family counts
        hw = hardware(FAMILY + CHIPS.replace("with pin a b c", "with pin c a").replace("with gpio a b", "with gpio a"),
                      "big")
        nums = {r.name: r.num for r in hw.resources}
        self.assertEqual((nums["pin_a00"], nums["pin_c00"], nums["pin_c15"]), (0, 32, 47))
        self.assertNotIn("pin_b00", nums)
        self.assertEqual((nums["dma_1_0"], nums["dma_2_0"], nums["dma_2_3"]), (0, 4, 7))

    def test_units_of_other_sizes(self):
        # nRF52840-like: P0.00 to P0.31 and P1.00 to P1.15, units of 32 and 16 pins
        text = """
            nodeflight-hardware version=1
            family nrf memory=host {
                pin name="pin_{unit}_{member:02}" {
                    units "0" members=32
                    units "1" members=16
                }
                gpio
            }
            chip qfn73 family=nrf {
                with pin 0 1
                with gpio 0 1
            }
            chip qfn48 family=nrf {
                with pin "1"
                with gpio "1"
            }
        """
        hw = hardware(text, "qfn73")
        nums = {r.name: r.num for r in hw.resources}
        self.assertEqual((nums["pin_0_00"], nums["pin_0_31"], nums["pin_1_00"], nums["pin_1_15"]), (0, 31, 32, 47))
        self.assertEqual(len(hw.resources), 32 + 16 + 1)
        source, header = hwdesc.generate_resource_index("t.nfchip", hw)
        self.assertIn("static const rs_unit_decl_t resource_index_pin_units[] = {\n"
                      "    { .num_base = 0, .members = 32, .index = 0, .name = '0' },\n"
                      "    { .num_base = 32, .members = 16, .index = 1, .name = '1' },\n};\n", source)
        self.assertIn("    /* pin_0_00 .. pin_1_15, pin_none: 49 resources */\n"
                      '    { .prefix = "pin", .kind = RS_TYPE_PIN, .member_sep = \'_\', .member_digits = 2, '
                      ".unit_count = 2, .units = resource_index_pin_units, .bit_base = 0 },\n", source)
        self.assertIn("\n#define RESOURCE_INDEX_BITS 48\n", header)
        self.assertEqual((tags(hw)[0], tags(hw)[31], tags(hw)[-1]), ("gpio_0_00", "gpio_0_31", "gpio_1_15"))
        # The numbers of a unit are those of the family on every chip
        hw = hardware(text, "qfn48")
        self.assertEqual([(r.name, r.num) for r in hw.resources][::16], [("pin_1_00", 32), ("pin_none", hwdesc.NUM_NONE)])
        self.assertEqual(len(tags(hw)), 16)
        source, _ = hwdesc.generate_resource_index("t.nfchip", hw)
        self.assertIn("    { .num_base = 32, .members = 16, .index = 1, .name = '1' },\n};\n", source)

    def test_single_unit(self):
        # RP2040-like: GPIO0 to GPIO29, one bank without a unit name
        text = """
            nodeflight-hardware version=1
            family rp memory=host {
                pin name="pin_{member:02}" {
                    units "" members=30
                }
                gpio
            }
            chip rp2040 family=rp {
                with pin ""
                with gpio ""
            }
        """
        hw = hardware(text, "rp2040")
        nums = {r.name: r.num for r in hw.resources}
        self.assertEqual((nums["pin_00"], nums["pin_29"]), (0, 29))
        self.assertEqual([r.name for r in hw.resources][-1], "pin_none")
        self.assertEqual(len(nums), 31)
        source, _ = hwdesc.generate_resource_index("t.nfchip", hw)
        self.assertIn("    { .num_base = 0, .members = 30, .index = 0, .name = 0 },\n};\n", source)
        self.assertIn('    { .prefix = "pin", .kind = RS_TYPE_PIN, .member_sep = 0, .member_digits = 2, '
                      ".unit_count = 1, .units = resource_index_pin_units, .bit_base = 0 },\n", source)
        self.assertEqual((tags(hw)[0], tags(hw)[-1]), ("gpio_00", "gpio_29"))

    def test_instances(self):
        hw = hardware(FAMILY + CHIPS, "big")
        # By type name, then in the order of the family: uart2 before uart1
        self.assertEqual(tags(hw)[:2], ["gpio_a00", "gpio_a01"])
        self.assertEqual(tags(hw)[32:], ["uart2", "uart1", "usb_vcp"])
        uart1 = hw.instances[33]
        self.assertEqual(uart1.storage, ("USART1", 0))
        self.assertEqual([(o.arg, o.resource, o.attr) for o in uart1.options],
                         [("pin_tx", "pin_a09", 7), ("pin_tx", "pin_c01", 0x0108), ("dma_tx", "dma_2_0", 4)])
        gpio = hw.instances[17]
        self.assertEqual((gpio.tag, [(o.arg, o.resource, o.attr) for o in gpio.options]),
                         ("gpio_b01", [("pin", "pin_b01", 0)]))

    def test_selection(self):
        hw = hardware(FAMILY + CHIPS, "small")
        self.assertEqual(tags(hw), [f"gpio_a{n:02d}" for n in range(16)] + ["uart2"])

    def test_no_resources(self):
        text = """
            nodeflight-hardware version=1
            family host memory=host {
                usb_vcp usb_vcp
            }
            chip host family=host {
                with usb_vcp usb_vcp
            }
        """
        hw = hardware(text, "host")
        self.assertEqual((hw.kinds, hw.resources, hw.bits, tags(hw)), ([], [], 0, ["usb_vcp"]))

    def test_repeated_option(self):
        # An exact repeat is kept: the CAP class lists it
        text = FAMILY.replace("pin_tx pin_none", "pin_tx pin_none\n        pin_tx pin_none")
        hw = hardware(text + CHIPS, "small")
        self.assertEqual([o.resource for o in hw.instances[-1].options][:2], ["pin_none", "pin_none"])

    def test_dma_channels(self):
        doc = FAMILY + CHIPS
        more = doc.replace('dma name="dma_{unit}_{member}"', 'dma name="dma_{unit}_{member}" channels=64')
        hw = hardware(more.replace("dma_tx dma_1_3 channel=4", "dma_tx dma_1_3 channel=40"), "small")
        uart2 = next(i for i in hw.instances if i.tag == "uart2")
        self.assertIn(("dma_1_3", 40), [(o.resource, o.attr) for o in uart2.options])

    def test_split_with(self):
        text = FAMILY + CHIPS.replace("    with uart uart1 uart2\n", "    with uart uart1\n    with uart uart2\n")
        self.assertEqual(tags(hardware(text, "big"))[32:34], ["uart2", "uart1"])


class Variants(unittest.TestCase):
    def test_choice(self):
        hw = hardware(VARIANTS, "cx")
        self.assertEqual(tags(hw), ["uart4", "uart1"])
        self.assertEqual([o.resource for o in hw.instances[0].options], ["pin_a00", "dma_1_4"])
        hw = hardware(VARIANTS, "cy")
        self.assertEqual(tags(hw), ["uart4"])
        self.assertEqual([o.resource for o in hw.instances[0].options], ["pin_b01", "pin_b02", "dma_1_4"])

    def test_rejected(self):
        cases = [
            (VARIANTS.replace("with uart uart1 uart4=x", "with uart uart1 uart4"), "cx",
             "Missing variant of uart4, expected uart4=<one of x, y>"),
            (VARIANTS.replace("uart4=x", "uart4=z"), "cx", "Unknown variant z of uart4, expected one of x, y"),
            (VARIANTS.replace("with uart uart1 uart4=x", "with uart uart1=x uart4=x"), "cx",
             "Invalid variant uart1=x, uart1 has no variants"),
            (VARIANTS.replace("UART4 3 variant=y", "UART4 3 variant=x"), "cx", "Duplicate variant x of uart4"),
            (VARIANTS.replace("UART4 3 variant=y", "UART4 3"), "cx",
             "Missing variant of uart4: every declaration of it needs variant="),
            (VARIANTS.replace("USART1 0 {", "USART1 0 variant=a {\npin_tx pin_none\ndma_tx dma_none\n}\n"
                              "uart uart1 USART1 0 {"), "cx",
             "Missing variant of uart1: every declaration of it needs variant="),
            # The other chip is checked too
            (VARIANTS.replace("with uart uart4=y", "with uart uart4"), "cx", "Missing variant of uart4"),
        ]
        for text, chip, message in cases:
            with self.subTest(message=message):
                with self.assertRaises(hwdesc.HwdescError) as ctx:
                    hardware(text, chip)
                self.assertIn(message, str(ctx.exception))


class Rejected(unittest.TestCase):
    def check(self, cases):
        for text, message in cases:
            with self.subTest(message=message):
                with self.assertRaises(hwdesc.HwdescError) as ctx:
                    hardware(text, "big")
                self.assertIn(message, str(ctx.exception))
                self.assertTrue(str(ctx.exception).startswith("[hwdesc error]: t.nfchip:"))

    def test_family(self):
        doc = FAMILY + CHIPS
        self.check([
            (doc.replace("pin_tx pin_a02 af=7", "pin_tx dma_1_0 channel=1"),
             "Invalid resource dma_1_0 for pin_tx, expected kind pin"),
            (doc.replace("pin_tx pin_a02 af=7", "pin_rx pin_a02 af=7"), "Unknown arg pin_rx of uart"),
            (doc.replace("pin_tx pin_a02 af=7", "pin_tx pin_d02 af=7"), "Unknown resource pin_d02 in family"),
            (doc.replace("pin_tx pin_a02 af=7", "pin_tx pin_a16 af=7"), "Unknown resource pin_a16 in family"),
            (doc.replace("dma_tx dma_1_3 channel=4", "dma_tx dma_3_0 channel=4"), "Unknown resource dma_3_0"),
            (doc.replace("dma_tx dma_1_3 channel=4", "dma_tx dma_1_3"), "Missing property channel"),
            (doc.replace("pin_tx pin_a02 af=7", "pin_tx pin_a02 af=16"), "Invalid af 16, expected 0 to 15"),
            (doc.replace("dma_tx dma_1_3 channel=4", "dma_tx dma_1_3 channel=40"),
             "Invalid channel 40, expected 0 to 15"),
            (doc.replace('dma name="dma_{unit}_{member}"', 'dma name="dma_{unit}_{member}" channels=64')
                .replace("dma_tx dma_1_3 channel=4", "dma_tx dma_1_3 channel=64"),
             "Invalid channel 64, expected 0 to 63"),
            (doc.replace('dma name="dma_{unit}_{member}"', 'dma name="dma_{unit}_{member}" channels=0'),
             "Invalid channels 0, expected 1 to 256"),
            (doc.replace('dma name="dma_{unit}_{member}"', 'dma name="dma_{unit}_{member}" channels=257'),
             "Invalid channels 257, expected 1 to 256"),
            (doc.replace('pin name="pin_{unit}{member:02}"', 'pin name="pin_{unit}{member:02}" channels=16'),
             "Unknown property channels of pin"),
            (doc.replace("pin_tx pin_a02 af=7", "pin_tx pin_a02 complementary=#true"), "Missing property af"),
            (doc.replace("pin_tx pin_none", "pin_tx pin_none af=1"), "Unknown property af"),
            (doc.replace("pin_tx pin_a02 af=7", "pin_tx pin_a02 af=7\n        pin_tx pin_a02 af=8"),
             "Conflicting option pin_a02 of pin_tx"),
            (doc.replace("        dma_tx dma_2_0 channel=4\n", ""), "Missing option of arg dma_tx in uart1"),
            (doc.replace("        dma_tx dma_2_0 channel=4\n", "        dma_tx dma_2_0 channel=4\n" * 254),
             "Invalid instance uart1, 256 options, expected at most 255"),
            (doc.replace("uart uart1 USART1", "uart uart2 USART1"), "Duplicate instance uart2"),
            (doc.replace("usb_vcp usb_vcp\n}", "usb_vcp uart1\n}"), "Duplicate instance uart1, also line"),
            (doc.replace("usb_vcp usb_vcp\n}", "usb_vcp gpio_a01\n}"), "Duplicate tag gpio_a01"),
            (doc.replace("uart uart1 USART1 0", "uart uart1 USART1 0.5"), "Invalid storage argument 0.5"),
            (doc.replace("usb_vcp usb_vcp\n}", "spi spi1\n}"), "Unknown peripheral type spi"),
            (doc.replace('    gpio\n', '    gpio ports="ab"\n'), "Unknown property ports of gpio"),
            (doc.replace('    gpio\n', '    uart\n'), "Invalid pin group of uart"),
            (doc.replace('    gpio\n', '    gpio\n    gpio gpio_x {\n        pin pin_a00\n    }\n'),
             "Invalid instance of gpio, type has a pin group"),
            (doc.replace('    dma name=', '    dma name="dma_{unit}_{member}" {\n        units "1" members=4\n    }\n'
                                         '    dma name='),
             "Duplicate dma node"),
            (doc.replace('pin name="pin_{unit}{member:02}"', 'pin name="pin_{unit}{member:02}" ref=GPIO_ID'),
             "Unknown property ref of pin"),
            (doc.replace('pin name="pin_{unit}{member:02}" {', 'pin ports="abc" {'), "Unknown property ports of pin"),
            (doc.replace('pin name="pin_{unit}{member:02}"', 'pin'), "Missing property name of pin"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "b" "c" members=21845'),
             "Invalid units of pin, 65535 members, expected fewer than 65535"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "b" "c" members=65535'),
             "Invalid members 65535, expected 1 to 65534"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "b" "c" members=0'),
             "Invalid members 0, expected 1 to 65534"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "b" "c"'), "Missing property members of units"),
            (doc.replace('units "a" "b" "c" members=16', 'units members=16'), "Missing unit names after units"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "b" "a" members=16'), "Duplicate unit a of pin"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "b" members=16\n        units "b" members=8'),
             "Duplicate unit b of pin"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "b" "cd" members=16'), "Invalid unit 'cd' of pin"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "B" "c" members=16'), "Invalid unit 'B' of pin"),
            (doc.replace('units "a" "b" "c" members=16', 'units "a" "" "c" members=16'),
             'Invalid unit "" of pin, expected a letter or a digit: name has {unit}'),
            (doc.replace('units "a" "b" "c" members=16', 'port "a" members=16'),
             "Unknown node port in pin, expected units"),
            (doc.replace('        units "a" "b" "c" members=16\n', ''), "Missing units of pin"),
            (doc.replace('"pin_{unit}{member:02}"', '"pin_{member:02}"'),
             'Invalid units of pin, expected one unit "": name has no {unit}'),
            (doc.replace('"dma_{unit}_{member}"', '"pin_{unit}_{member}"'), "Invalid name 'pin_{unit}_{member}' of dma"),
            (doc.replace('"dma_{unit}_{member}"', '"dma_{unit}1{member}"'), "Invalid name 'dma_{unit}1{member}' of dma"),
            (doc.replace('"dma_{unit}_{member}"', '"dma_{unit}__{member}"'), "Invalid name 'dma_{unit}__{member}'"),
            (doc.replace('"dma_{unit}_{member}"', '"dma_{member}_{unit}"'), "Invalid name 'dma_{member}_{unit}'"),
            (doc.replace('"dma_{unit}_{member}"', '"dma_{unit}_{member:2}"'), "Invalid name 'dma_{unit}_{member:2}'"),
            (doc.replace('"dma_{unit}_{member}"', '"dma_{unit}\'{member}"'), "Invalid name \"dma_{unit}'{member}\""),
            (doc.replace('"dma_{unit}_{member}"', '"dma_{unit} {member}"'), "Invalid name 'dma_{unit} {member}'"),
            (doc.replace("family fam memory=host {", "family fam memory=host {\n    usb_vcp usb_vcp2\n"),
             "Invalid order of pin, expected pin and dma before the instances"),
            (doc.replace("chip small family=fam", "chip small family=other"), "Unknown family other"),
            (doc.replace("chip small family=fam", "chip big family=fam"), "Duplicate chip big"),
            (doc.replace("nodeflight-hardware version=1", "nodeflight-hardware version=2"), "Unsupported version 2"),
            (doc.replace("nodeflight-hardware version=1", ""), "Missing nodeflight-hardware version=1 first"),
        ])

    def test_chip(self):
        doc = FAMILY + CHIPS
        self.check([
            (doc.replace("with uart uart1 uart2", "with uart uart1 uart3"), "Unknown instance uart3 of uart"),
            (doc.replace("with uart uart1 uart2", "with uart uart1 usb_vcp"), "Unknown instance usb_vcp of uart"),
            (doc.replace("with uart uart1 uart2", "with uart uart1 uart2 uart1"), "Duplicate instance uart1 in chip"),
            (doc.replace("with pin a b c", "with pin a b"), "Unknown resource pin_c01 of uart1 on chip big"),
            (doc.replace("with dma 1 2", "with dma 1"), "Unknown resource dma_2_0 of uart1 on chip big"),
            (doc.replace("with dma 1 2", "with dma 1 3"), "Unknown unit 3 of dma, expected one of 1, 2"),
            (doc.replace("with pin a b c", "with pin a b d"), "Unknown unit 'd' of pin, expected one of a, b, c"),
            (doc.replace("with pin a b c", "with pin a b b"), "Duplicate unit b in with pin"),
            (doc.replace("with pin a b c", "with pin a b\n    with pin b"), "Duplicate unit b in with pin"),
            (doc.replace("with gpio a b", "with gpio a d"), "Unknown unit 'd' of pin group gpio"),
            (doc.replace("with gpio a b", "with gpio a b a"), "Duplicate unit a in with gpio"),
            (doc.replace("with pin a b c", "with pin a c"), "Unknown unit b of pin group gpio on chip"),
            (doc.replace("with gpio a b", "with gpio a b\n    sram x"), "Unknown node sram in chip"),
            (doc.replace("with usb_vcp usb_vcp", "with spi spi1"), "Unknown peripheral type spi"),
        ])

    def test_resource_order(self):
        # The numbering of the CAP class differs from the order of the names: a member without leading zeros past 9,
        # units out of the order of their names
        self.check([
            (FAMILY.replace('units "1" "2" members=4', 'units "1" "2" members=12') + CHIPS,
             "t.nfchip:26: Invalid resource order of chip small: dma_1_2 (2) at 2, expected dma_1_10 (10)"),
            (FAMILY.replace('units "a" "b" "c" members=16', 'units "a" "c" "b" members=16') + CHIPS,
             "t.nfchip:32: Invalid resource order of chip big: pin_c00 (16) at 25, expected pin_b00 (32)"),
        ])

    def test_claim_bits(self):
        text = """
            nodeflight-hardware version=1
            family fam memory=host {
                pin name="pin_{unit}{member:05}" {
                    units "a" "b" members=32767
                }
                dma name="dma_{unit}_{member}" {
                    units "1" members=8
                }
            }
            chip big family=fam {
                with pin a b
                with dma 1
            }
        """
        self.check([(text, "Invalid resources of chip big: 65542 claim bits, expected at most 65536")])

    def test_missing_chip(self):
        with self.assertRaises(hwdesc.HwdescError) as ctx:
            hardware(FAMILY + CHIPS, "other")
        self.assertIn("Missing chip other, expected one of big, small", str(ctx.exception))


class Members(unittest.TestCase):
    """The property members of with pin and with dma, on the chip big of the fixtures."""

    ALL = FAMILY + CHIPS
    # Without uart1, whose pin_tx has no pin_none
    UART2 = ALL.replace("with uart uart1 uart2", "with uart uart2")

    def limited(self, pins: str, text: str = ALL) -> hwdesc.Hardware:
        """Returns the tables of the chip big with other `with pin` nodes."""
        return hardware(text.replace("with pin a b c", pins), "big")

    def options(self, hw: hwdesc.Hardware, tag: str) -> list:
        return [o.resource for i in hw.instances if i.tag == tag for o in i.options]

    def check(self, text: str, message: str) -> None:
        with self.subTest(message=message):
            with self.assertRaises(hwdesc.HwdescError) as ctx:
                hardware(text, "big")
            self.assertEqual(str(ctx.exception), f"[hwdesc error]: t.nfchip:{message}")

    def test_units(self):
        # The limit of port a does not shift the numbers of port b, nor change the claim bits
        full = hardware(self.ALL, "big")
        hw = self.limited("with pin a members=10\n    with pin b members=3\n    with pin c")
        pins = [r for r in hw.resources if r.kind == "pin"]
        self.assertEqual([(r.name, r.num) for r in pins],
                         [(f"pin_a{m:02d}", m) for m in range(10)] + [(f"pin_b{m:02d}", 16 + m) for m in range(3)]
                         + [(f"pin_c{m:02d}", 32 + m) for m in range(16)] + [("pin_none", hwdesc.NUM_NONE)])
        self.assertEqual((hw.bit_bases, hw.bits), (full.bit_bases, full.bits))
        source, header = hwdesc.generate_resource_index("t.nfchip", hw)
        self.assertIn("static const rs_unit_decl_t resource_index_pin_units[] = {\n"
                      "    { .num_base = 0, .members = 10, .index = 0, .name = 'a' },\n"
                      "    { .num_base = 16, .members = 3, .index = 1, .name = 'b' },\n"
                      "    { .num_base = 32, .members = 16, .index = 2, .name = 'c' },\n};\n", source)
        self.assertIn("/* pin_a00 .. pin_c15, pin_none: 30 resources */", source)
        self.assertIn("\n#define RESOURCE_INDEX_BITS 56\n", header)

    def test_one_limit_for_several_units(self):
        hw = self.limited("with pin c a members=10\n    with pin b")
        self.assertEqual([(u.name, u.num_base, u.members) for u in hw.kinds[1].units],
                         [("a", 0, 10), ("b", 16, 16), ("c", 32, 10)])

    def test_all_members(self):
        self.assertEqual(self.limited("with pin a b c members=16"), hardware(self.ALL, "big"))

    def test_other_chip(self):
        # The limit is that of the chip, not of the family
        text = self.ALL.replace("with pin a b c", "with pin a b c members=10")
        self.assertEqual(hardware(text, "small"), hardware(self.ALL, "small"))

    def test_options_left_out(self):
        text = self.ALL.replace("pin_tx pin_c01 af=8 complementary=#true", "pin_tx pin_c01 af=8\n        pin_tx pin_a10 af=7")
        hw = self.limited("with pin a members=10\n    with pin b c", text)
        self.assertEqual(self.options(hw, "uart1"), ["pin_a09", "pin_c01", "dma_2_0"])
        source, _ = hwdesc.generate_peripheral_index("t.nfchip", hw, types())
        self.assertNotIn("pin_a10", source)
        self.assertIn(".storage = UART_DEF(USART1, 0), .num_rscs_opts = 3 },", source)

    def test_none_left(self):
        # pin_none is an option where the description lists it
        hw = self.limited("with pin a members=2\n    with pin b", self.UART2)
        self.assertEqual(self.options(hw, "uart2"), ["pin_none", "dma_none", "dma_1_3"])

    def test_group(self):
        hw = self.limited("with pin a members=10\n    with pin b members=3\n    with pin c")
        self.assertEqual([t for t in tags(hw) if t.startswith("gpio_")],
                         [f"gpio_a{m:02d}" for m in range(10)] + [f"gpio_b{m:02d}" for m in range(3)])

    def test_dma(self):
        text = self.UART2.replace("with dma 1 2", "with dma 1 members=3\n    with dma 2 members=1")
        hw = hardware(text, "big")
        self.assertEqual([(r.name, r.num) for r in hw.resources if r.kind == "dma"],
                         [("dma_1_0", 0), ("dma_1_1", 1), ("dma_1_2", 2), ("dma_2_0", 4), ("dma_none", hwdesc.NUM_NONE)])
        self.assertEqual(self.options(hw, "uart2"), ["pin_none", "dma_none", "pin_a02"])
        self.assertEqual(hw.bit_bases, [0, 8])

    def test_name_order(self):
        # The names of members without leading zeros sort by number up to 9
        text = self.UART2.replace('units "1" "2" members=4', 'units "1" "2" members=12')
        text = text.replace("with dma 1\n", "with dma 1 members=10\n").replace("with dma 1 2", "with dma 1 2 members=10")
        self.assertEqual(len(hardware(text, "big").resources), 10 + 10 + 1 + 48 + 1)

    def test_rejected(self):
        def pins(nodes: str) -> str:
            return self.ALL.replace("with pin a b c", nodes)

        for value, shown in (("0", "0"), ("-1", "-1"), ("17", "17"), ("1.5", "1.5"), ('"8"', "8"), ("#true", "True")):
            self.check(pins(f"with pin a b c members={value}"), f"33: Invalid members {shown}, expected 1 to 16")
        self.check(self.ALL.replace("with dma 1 2", "with dma 1 2 members=5"), "34: Invalid members 5, expected 1 to 4")
        # The smallest unit of the node bounds the limit
        self.check(pins("with pin a b c members=9").replace('units "a" "b" "c" members=16',
                                                            'units "a" "b" members=16\n        units "c" members=8'),
                   "34: Invalid members 9, expected 1 to 8")
        self.check(pins("with pin a b c\n    with pin members=4"), "34: Missing unit names after with pin")
        self.check(pins("with pin a b c pins=4"), "33: Unknown property pins of with pin")
        self.check(pins("with pin a b c\n    with pin a members=4"), "34: Duplicate unit a in with pin")
        self.check(self.ALL.replace("with gpio a b", "with gpio a b members=4"),
                   "35: Unknown property members of with gpio")
        self.check(self.ALL.replace("with uart uart1 uart2", "with uart uart1 uart2 members=4"),
                   "36: Invalid variant 4 of members")
        # An option on a unit that the chip lacks, or on no resource of the family, stays an error
        self.check(pins("with pin a b members=10"), "20: Unknown resource pin_c01 of uart1 on chip big")
        self.check(pins("with pin a b c members=10").replace("pin_tx pin_a02", "pin_tx pin_a16"),
                   "15: Unknown resource pin_a16 in family")
        # An argument without options, of a pin and of a DMA stream
        self.check(pins("with pin a b c members=1"),
                   "18: Missing option of arg pin_tx in uart1 on chip big: every pin beyond members")
        self.check(self.ALL.replace("dma_tx dma_2_0", "dma_tx dma_2_3").replace("with dma 1 2", "with dma 1 2 members=3"),
                   "18: Missing option of arg dma_tx in uart1 on chip big: every dma beyond members")

    def test_every_chip(self):
        with self.assertRaises(hwdesc.HwdescError) as ctx:
            hardware(self.ALL.replace("with pin a b\n", "with pin a b members=17\n"), "big")
        self.assertIn("Invalid members 17, expected 1 to 16", str(ctx.exception))


def numbered_types() -> dict:
    """The fixture types, with uart numbered by its second storage argument, from 0."""
    out = types()
    uart = out["uart"].decl
    numbered = moddesc.PeripheralType(uart.name, uart.type, uart.line, moddesc.Numbered(2, 0, 1), uart.args)
    out["uart"] = hwdesc.PpType(numbered, "uart", "drv/uart.h")
    return out


class Units(unittest.TestCase):
    def test_slots(self):
        # The highest unit in the family, variants and instances of other chips included: uart4 is unit 3
        for chip in ("cx", "cy"):
            with self.subTest(chip=chip):
                hw = hwdesc.parse_hardware("t.nfchip", textwrap.dedent(VARIANTS), chip, numbered_types())
                self.assertEqual(hw.units, {"uart": 4})
                _, header = hwdesc.generate_peripheral_index("t.nfchip", hw, numbered_types())
                self.assertIn("\n#define PERIPHERAL_INDEX_UART_UNITS 4\n", header)

    def test_unnumbered(self):
        hw = hardware(FAMILY + CHIPS, "big")
        self.assertEqual(hw.units, {})
        _, header = hwdesc.generate_peripheral_index("t.nfchip", hw, types())
        self.assertNotIn("UNITS", header)

    def test_no_instances(self):
        text = """
            nodeflight-hardware version=1
            family fam memory=host {
                usb_vcp usb_vcp
            }
            chip c family=fam {
                with usb_vcp usb_vcp
            }
        """
        hw = hwdesc.parse_hardware("t.nfchip", textwrap.dedent(text), "c", numbered_types())
        self.assertEqual(hw.units, {"uart": 0})

    def test_invalid_unit(self):
        cases = [
            (VARIANTS.replace("uart uart1 USART1 0 {", "uart uart1 USART1 {"),
             "t.nfchip:20: Missing unit of uart1, expected integer >= 0 as storage argument 2"),
            (VARIANTS.replace("uart uart4 UART4 3 variant=y {", "uart uart4 UART4 UNIT variant=y {"),
             "t.nfchip:15: Invalid unit 'UNIT' of uart4, expected integer >= 0 as storage argument 2"),
        ]
        for text, message in cases:
            with self.subTest(message=message):
                with self.assertRaises(hwdesc.HwdescError) as ctx:
                    hwdesc.parse_hardware("t.nfchip", textwrap.dedent(text), "cx", numbered_types())
                self.assertIn(message, str(ctx.exception))


class Generate(unittest.TestCase):
    def test_peripheral_index(self):
        source, header = hwdesc.generate_peripheral_index("t.nfchip, chip big", hardware(FAMILY + CHIPS, "big"), types())
        self.assertIn('#include "drv/gpio.h"\n#include "drv/uart.h"\n#include "drv/usb_vcp.h"\n', source)
        self.assertIn("static const pp_inst_rs_t peripheral_index_uart1_rscs[] = {\n"
                      "    { .attr = 7, .num = 9, .kind = RS_TYPE_PIN, .arg_nr = UART_ARG_PIN_TX }, /* pin_a09 */\n"
                      "    { .attr = 264, .num = 33, .kind = RS_TYPE_PIN, .arg_nr = UART_ARG_PIN_TX }, /* pin_c01 */\n"
                      "    { .attr = 4, .num = 4, .kind = RS_TYPE_DMA, .arg_nr = UART_ARG_DMA_TX }, /* dma_2_0 */\n};",
                      source)
        self.assertIn("    { .attr = 0, .num = RS_NUM_NONE, .kind = RS_TYPE_PIN, .arg_nr = UART_ARG_PIN_TX }, "
                      "/* pin_none */\n", source)
        self.assertIn('    { .decl = &uart_md_uart, .tag = "uart1", .rscs = peripheral_index_uart1_rscs, '
                      ".storage = UART_DEF(USART1, 0), .num_rscs_opts = 3 },", source)
        # A type without arguments has no option list
        self.assertNotIn("peripheral_index_usb_vcp_rscs", source)
        self.assertIn('    { .decl = &usb_vcp_md_usb_vcp, .tag = "usb_vcp", .rscs = NULL, '
                      ".storage = NULL, .num_rscs_opts = 0 },", source)
        self.assertIn("const int peripheral_index_count = 35;", source)
        self.assertIn("extern const pp_inst_decl_t peripheral_index[];", header)
        self.assertNotIn("big", header)

    def test_resource_index(self):
        source, header = hwdesc.generate_resource_index("t.nfchip, chip small", hardware(FAMILY + CHIPS, "small"))
        self.assertIn('#include "resource_index.h"\n\n#include <stddef.h>\n\n'
                      "static const rs_unit_decl_t resource_index_dma_units[] = {\n"
                      "    { .num_base = 0, .members = 4, .index = 0, .name = '1' },\n};\n\n"
                      "static const rs_unit_decl_t resource_index_pin_units[] = {\n"
                      "    { .num_base = 0, .members = 16, .index = 0, .name = 'a' },\n"
                      "    { .num_base = 16, .members = 16, .index = 1, .name = 'b' },\n};\n\n"
                      "const rs_kind_decl_t resource_index_kinds[] = {\n"
                      "    /* dma_1_0 .. dma_1_3, dma_none: 5 resources */\n"
                      '    { .prefix = "dma", .kind = RS_TYPE_DMA, .member_sep = \'_\', .member_digits = 1, '
                      ".unit_count = 1, .units = resource_index_dma_units, .bit_base = 0 },\n"
                      "    /* pin_a00 .. pin_b15, pin_none: 33 resources */\n"
                      '    { .prefix = "pin", .kind = RS_TYPE_PIN, .member_sep = 0, .member_digits = 2, '
                      ".unit_count = 2, .units = resource_index_pin_units, .bit_base = 8 },\n};\n", source)
        self.assertIn("const int resource_index_kind_count = 2;", source)
        self.assertIn("extern const rs_kind_decl_t resource_index_kinds[];", header)
        # Every unit of the family: DMA2 and port c too
        self.assertIn("\n#define RESOURCE_INDEX_BITS 56\n", header)

    def test_kind_without_units(self):
        # with pin and no units: pin_none alone
        hw = hardware(FAMILY + CHIPS.replace("with pin a b\n", "with pin\n").replace("    with gpio a\n", "")
                      .replace("    with uart uart2\n", ""), "small")
        source, _ = hwdesc.generate_resource_index("t.nfchip", hw)
        self.assertIn('    { .prefix = "pin", .kind = RS_TYPE_PIN, .member_sep = 0, .member_digits = 2, '
                      ".unit_count = 0, .units = NULL, .bit_base = 8 },\n", source)
        self.assertNotIn("resource_index_pin_units", source)
        self.assertEqual([r.name for r in hw.resources][-2:], ["dma_none", "pin_none"])

    def test_empty(self):
        text = """
            nodeflight-hardware version=1
            family host memory=host {
            }
            chip host family=host {
            }
        """
        hw = hardware(text, "host")
        pp, _ = hwdesc.generate_peripheral_index("t.nfchip", hw, types())
        rs, rs_h = hwdesc.generate_resource_index("t.nfchip", hw)
        self.assertIn("    { .decl = NULL }\n};\n\nconst int peripheral_index_count = 0;", pp)
        self.assertIn("    { .kind = 0 }\n};\n\nconst int resource_index_kind_count = 0;", rs)
        self.assertIn("\n#define RESOURCE_INDEX_BITS 0\n", rs_h)


FLASH_FAMILY = """
nodeflight-hardware version=1

family fam memory=flash {
    usb_vcp usb_vcp
}
chip one family=fam {
    with usb_vcp usb_vcp
    flash origin=0x08000000 size="512K" sectors="16K*4 64K 128K*3"
    ram ram origin=0x20000000 size="256K"
}
chip two family=fam {
    flash origin=0x08000000 size="1M" sectors="32K*4 128K 256K*3"
    ram ram_tcm origin=0x20000000 size="64K"
    ram ram origin=0x20010000 size="240K"
    ram ram2 origin=0x2004c000 size="16K"
}
"""


def chip(text: str, name: str) -> hwdesc.Chip:
    return hwdesc.parse_chip("t.nfchip", textwrap.dedent(text), name, types())


def regions(memory: hwdesc.MemoryMap) -> list:
    return [(r.name, r.attrs, r.origin, r.length) for r in memory.regions]


class Memory(unittest.TestCase):
    def test_sizes(self):
        self.assertEqual(hwdesc.parse_size("16"), 16)
        self.assertEqual(hwdesc.parse_size("16K"), 16 * 1024)
        self.assertEqual(hwdesc.parse_size("2M"), 2 * 1024 * 1024)
        self.assertEqual(hwdesc.parse_sectors("16K*4 64K 128K*3"), (16384,) * 4 + (65536,) + (131072,) * 3)
        for text in ("16Q", "K", "0K", "16k", "-16K", "16K*0", "16K*x", "16K*", "*2", "16K"):
            with self.subTest(text=text):
                with self.assertRaises(ValueError):
                    hwdesc.parse_sectors(text)
        self.assertEqual(hwdesc.format_size(384 * 1024), "384K")
        self.assertEqual(hwdesc.format_size(1024 * 1024), "1M")
        self.assertEqual(hwdesc.format_size(100), "0x64")

    def test_regions(self):
        one = chip(FLASH_FAMILY, "one").memory
        self.assertEqual(regions(one), [
            ("RAM", "xrw", 0x20000000, 256 * 1024),
            ("FLASH_APP", "rx", 0x08000000, 384 * 1024),
            ("FLASH_L1CONF", "rx", 0x08060000, 128 * 1024),
        ])
        two = chip(FLASH_FAMILY, "two").memory
        # The RAM regions in the order of the description, then the flash
        self.assertEqual(regions(two), [
            ("RAM_TCM", "xrw", 0x20000000, 64 * 1024),
            ("RAM", "xrw", 0x20010000, 240 * 1024),
            ("RAM2", "xrw", 0x2004c000, 16 * 1024),
            ("FLASH_APP", "rx", 0x08000000, 768 * 1024),
            ("FLASH_L1CONF", "rx", 0x080c0000, 256 * 1024),
        ])

    def test_stack(self):
        ram = 'ram ram origin=0x20000000 size="256K"'

        def stack(text):
            return chip(text, "one").memory.stack.name

        self.assertEqual(stack(FLASH_FAMILY), "RAM")
        # Two regions below, in any order, and one above
        self.assertEqual(stack(FLASH_FAMILY.replace(ram, """ram ram origin=0x20010000 size="64K"
    ram above origin=0x20020000 size="16K"
    ram low origin=0x20000000 size="32K"
    ram mid origin=0x20008000 size="32K\"""")), "LOW")
        # A region with a gap below the RAM, such as the CCM RAM of the F405
        self.assertEqual(stack(FLASH_FAMILY.replace(ram, ram + '\n    ram ccm origin=0x10000000 size="64K"')), "RAM")

    def test_fast_code(self):
        ram = 'ram ram origin=0x20000000 size="256K"'
        with_code = FLASH_FAMILY.replace(ram, ram + '\n    ram ram_code origin=0x00002000 size="8K"')
        self.assertEqual(chip(FLASH_FAMILY, "one").memory.fast_code.name, "FLASH_APP")
        self.assertEqual(chip(with_code, "one").memory.fast_code.name, "RAM_CODE")
        self.assertIn('REGION_ALIAS("FAST_CODE", RAM_CODE)',
                      hwdesc.generate("t.nfchip", "one", types(), textwrap.dedent(with_code), True)["memory.ld"])

    def test_l1conf(self):
        flash = 'sectors="16K*4 64K 128K*3"'
        small = FLASH_FAMILY.replace('size="512K" ' + flash, 'size="256K" sectors="2K*128"')

        def flash_regions(text):
            return regions(chip(text, "one").memory)[1:]

        # The last sector without l1conf
        self.assertEqual(flash_regions(small), [
            ("FLASH_APP", "rx", 0x08000000, 254 * 1024),
            ("FLASH_L1CONF", "rx", 0x0803f800, 2 * 1024),
        ])
        # A run of sectors
        self.assertEqual(flash_regions(small.replace('"2K*128"', '"2K*128" l1conf="64K"')), [
            ("FLASH_APP", "rx", 0x08000000, 192 * 1024),
            ("FLASH_L1CONF", "rx", 0x08030000, 64 * 1024),
        ])
        # Sectors of different sizes, all but the first
        self.assertEqual(flash_regions(FLASH_FAMILY.replace(flash, flash + ' l1conf="496K"')), [
            ("FLASH_APP", "rx", 0x08000000, 16 * 1024),
            ("FLASH_L1CONF", "rx", 0x08004000, 496 * 1024),
        ])

    def test_host(self):
        text = """
            nodeflight-hardware version=1
            family host memory=host {
            }
            chip host family=host {
            }
        """
        self.assertEqual(chip(text, "host").memory, hwdesc.HostImage())

    def test_generate(self):
        files = hwdesc.generate("t.nfchip", "two", types(), textwrap.dedent(FLASH_FAMILY), True)
        self.assertEqual(files["memory.ld"].split("\n")[4:], [
            "MEMORY",
            "{",
            "RAM_TCM (xrw)     : ORIGIN = 0x20000000, LENGTH = 64K",
            "RAM (xrw)         : ORIGIN = 0x20010000, LENGTH = 240K",
            "RAM2 (xrw)        : ORIGIN = 0x2004c000, LENGTH = 16K",
            "FLASH_APP (rx)    : ORIGIN = 0x08000000, LENGTH = 768K",
            "FLASH_L1CONF (rx) : ORIGIN = 0x080c0000, LENGTH = 256K",
            "}",
            "",
            "/* Below its start is no RAM, so an overflow of a stack there reaches no other data */",
            'REGION_ALIAS("RAM_STACK", RAM_TCM)',
            "",
            "/* The code of .text.fast.* runs here */",
            'REGION_ALIAS("FAST_CODE", FLASH_APP)',
            "",
        ])
        self.assertIn("Source: t.nfchip, chip two */", files["memory.ld"])
        files = hwdesc.generate("t.nfchip", "two", types(), textwrap.dedent(FLASH_FAMILY), False)
        self.assertNotIn("memory.ld", files)

    def test_generate_host(self):
        text = FAMILY + CHIPS
        with self.assertRaises(hwdesc.HwdescError) as ctx:
            hwdesc.generate("t.nfchip", "big", types(), textwrap.dedent(text), True)
        self.assertEqual(str(ctx.exception), "[hwdesc error]: t.nfchip:32: Missing memory map of chip big: "
                                             "family has memory=host, the target links it to flash")

    def test_rejected(self):
        doc = FLASH_FAMILY
        one_flash = 'flash origin=0x08000000 size="512K" sectors="16K*4 64K 128K*3"'
        one_ram = 'ram ram origin=0x20000000 size="256K"'
        cases = [
            (doc.replace('sectors="16K*4 64K 128K*3"', 'sectors="16K*4 64K 128K*2"'),
             "t.nfchip:9: Invalid sectors, total 384K, expected size 512K"),
            (doc.replace('sectors="16K*4 64K 128K*3"', 'sectors="16K*4 64Q 128K*3"'),
             "t.nfchip:9: Invalid size '64Q', expected <n>, <n>K or <n>M, n above 0"),
            (doc.replace('sectors="16K*4 64K 128K*3"', 'sectors="16K*0 64K 128K*3"'),
             "t.nfchip:9: Invalid sector count '0' in '16K*0'"),
            (doc.replace('sectors="16K*4 64K 128K*3"', 'sectors="512K"'), "Invalid sectors '512K', expected at least two"),
            (doc.replace('size="512K" sectors', 'size=512 sectors'), "t.nfchip:9: Expected string for size"),
            (doc.replace(one_flash, one_flash + ' l1conf="64Q"'),
             "t.nfchip:9: Invalid size '64Q', expected <n>, <n>K or <n>M, n above 0"),
            (doc.replace(one_flash, one_flash + ' l1conf=131072'), "t.nfchip:9: Expected string for l1conf"),
            (doc.replace(one_flash, one_flash + ' l1conf="192K"'),
             "t.nfchip:9: Invalid l1conf 192K, expected total of whole sectors at end of flash"),
            (doc.replace(one_flash, one_flash + ' l1conf="1M"'),
             "t.nfchip:9: Invalid l1conf 1M, expected total of whole sectors at end of flash"),
            (doc.replace(one_flash, one_flash + ' l1conf="512K"'),
             "t.nfchip:9: Invalid l1conf 512K, expected at least one sector left for program"),
            (doc.replace('ram ram2 origin=0x2004c000', 'ram ram2 origin=0x2004b000'),
             "t.nfchip:16: Overlapping regions RAM 0x20010000-0x2004c000 and RAM2 0x2004b000-0x2004f000"),
            (doc.replace('ram ram_tcm origin=0x20000000 size="64K"', 'ram ram_tcm origin=0x20000000 size="68K"'),
             "t.nfchip:15: Overlapping regions RAM_TCM 0x20000000-0x20011000 and RAM 0x20010000-0x2004c000"),
            (doc.replace(one_ram, 'ram ram origin=0x08070000 size="256K"'),
             "t.nfchip:10: Overlapping regions FLASH_L1CONF 0x08060000-0x08080000 and RAM 0x08070000-0x080b0000"),
            (doc.replace(one_ram, one_ram + '\n    ram ram origin=0x30000000 size="1K"'), "Duplicate region RAM, also line 10"),
            (doc.replace(one_ram, one_ram + '\n    ram flash_app origin=0x30000000 size="1K"'),
             "Duplicate region FLASH_APP"),
            (doc.replace(one_flash, one_flash + "\n    " + one_flash), "t.nfchip:10: Duplicate flash node, also line 9"),
            (doc.replace(one_flash, ""), "t.nfchip:7: Missing flash node in chip one, family fam has memory=flash"),
            (doc.replace(one_ram, 'ram ram1 origin=0x20000000 size="256K"'), "t.nfchip:7: Missing ram ram in chip one, region RAM of data and stack"),
            (doc.replace(one_ram, 'ram Ram origin=0x20000000 size="256K"'), "Invalid ram name 'Ram'"),
            (doc.replace(one_ram, 'ram origin=0x20000000 size="256K"'), "Expected one name after ram"),
            (doc.replace(one_ram, 'ram ram origin="0x20000000" size="256K"'), "Invalid origin 0x20000000"),
            (doc.replace(one_ram, 'ram ram origin=0xfffff000 size="8K"'),
             "Invalid region RAM, ends at 0x100001000, beyond 32-bit addresses"),
            (doc.replace(one_ram, 'ram ram origin=0x20000000'), "Missing property size of ram"),
            (doc.replace(one_flash, 'flash main origin=0x08000000 size="512K" sectors="16K*4 64K 128K*3"'),
             "Unexpected argument of flash"),
            (doc.replace("memory=flash", "memory=rom"), "t.nfchip:4: Invalid memory 'rom', expected one of host, flash"),
            (doc.replace(" memory=flash", ""), "t.nfchip:4: Missing property memory of family"),
            # The other chip is checked too
            (doc.replace('size="1M"', 'size="2M"'), "t.nfchip:13: Invalid sectors, total 1M, expected size 2M"),
            (FAMILY + CHIPS.replace("    with uart uart2\n", "    with uart uart2\n    " + one_ram + "\n"),
             "Unexpected ram in chip small, family fam has memory=host"),
        ]
        for text, message in cases:
            with self.subTest(message=message):
                with self.assertRaises(hwdesc.HwdescError) as ctx:
                    chip(text, "one" if "memory=host" not in text else "big")
                self.assertIn(message, str(ctx.exception))
                self.assertTrue(str(ctx.exception).startswith("[hwdesc error]: t.nfchip:"))


if __name__ == "__main__":
    unittest.main()
