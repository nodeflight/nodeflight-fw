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
Tests for hwdesc_check.py: the mapping of the data to instances and options,
and the comparison with a description, on inline fixtures. No network, no
files.

Run with:
    python3 -I tools/hwdesc_check_tests.py
"""

import os
import sys
import textwrap
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hwdesc_check as hc  # noqa: E402
from hwdesc_check import Mark  # noqa: E402

hwdesc = hc.hwdesc
moddesc = hc.moddesc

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
    "timer": """
        peripheral timer type=pwm {
            doc "Timer channel."
            arg pin kind=pin {
                doc "Pin."
            }
            arg dma kind=dma {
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

# The uart map of TYPE_MAP has four args; the fixture type has two
UART_MAP = hc.TypeMap("uart", tag="uart{n}", peripherals=("USART{n}", "UART{n}"), args={
    "pin_tx": hc.PinArg(("TX",)),
    "dma_tx": hc.DmaArg("TX"),
})


def types() -> dict:
    out = {}
    for stem, text in TYPES_KDL.items():
        pps = moddesc.parse_peripherals(f"{stem}.nfperiph", "nodeflight-peripherals version=1\n" + textwrap.dedent(text))
        out[stem] = hwdesc.PpType(pps[0], stem, f"drv/{stem}.h")
    return out


FAMILY = """
nodeflight-hardware version=1

family fam memory=flash {
    pin name="pin_{unit}{member:02}" {
        units "a" "b" "c" members=16
    }
    dma name="dma_{unit}_{member}" {
        units "1" "2" members=8
    }
    gpio
    uart uart1 USART1 0 {
        pin_tx pin_none
        dma_tx dma_none
        pin_tx pin_a09 af=7
        dma_tx dma_2_7 channel=4
    }
    timer tim1_ch1 1 1 IRQ {
        pin pin_none
        pin pin_a07 af=1 complementary=#true
        pin pin_a08 af=1
        dma dma_2_6 channel=0
        dma dma_none
    }
    timer tim6_ch1 6 1 IRQ {
        pin pin_none
        dma dma_none
    }
    usb_vcp usb_vcp
}
"""

CHIP = """
chip fam1 family=fam {
    with pin a b
    with dma 1 2
    with gpio a b
    with uart uart1
    with timer tim1_ch1 tim6_ch1
    with usb_vcp usb_vcp
    flash origin=0x08000000 size="128K" sectors="16K*4 64K"
    ram ram_tcm origin=0x20000000 size="64K"
    ram ram origin=0x20010000 size="192K"
}
"""


def chip(family: str = FAMILY, chip_text: str = CHIP) -> hwdesc.Chip:
    return hwdesc.parse_chip("fam.nfchip", textwrap.dedent(family + chip_text), "fam1", types())


def pins(ports: str, count: int = 16) -> list:
    return [{"name": f"P{p.upper()}{n}"} for p in ports for n in range(count)]


def memory(sectors=((0x08000000, 0x10000, 0x4000), (0x08010000, 0x10000, 0x10000)),
           ram=((0x20000000, 0x10000), (0x20010000, 0x30000))) -> list:
    out = [{"name": f"BANK_1_REGION_{i + 1}", "kind": "flash", "address": a, "size": s,
            "settings": {"erase_size": e}} for i, (a, s, e) in enumerate(sectors)]
    out.append({"name": "OTP", "kind": "flash", "address": 0x1ff0f000, "size": 1056, "settings": {"erase_size": 0}})
    out += [{"name": f"RAM{i}", "kind": "ram", "address": a, "size": s} for i, (a, s) in enumerate(ram)]
    return [out]


def part(peripherals: list, port_pins: list = None, layouts: list = None) -> dict:
    """Returns a part document with the given peripherals, the pins of ports a and b, DMA1 and DMA2."""
    return {
        "memory": layouts if layouts is not None else memory(),
        "cores": [{
            "pins": port_pins if port_pins is not None else pins("ab"),
            "dma_channels": [{"name": f"DMA{c}_CH{s}"} for c in (1, 2) for s in range(8)],
            "peripherals": peripherals,
        }],
    }


USART1 = {"name": "USART1",
          "pins": [{"pin": "PA9", "signal": "TX", "af": 7}, {"pin": "PA12", "signal": "RTS", "af": 7}],
          "dma_channels": [{"signal": "TX", "channel": "DMA2_CH7", "request": 4}]}
TIM1 = {"name": "TIM1",
        "pins": [{"pin": "PA7", "signal": "CH1N", "af": 1}, {"pin": "PA8", "signal": "CH1", "af": 1}],
        "dma_channels": [{"signal": "CH1", "channel": "DMA2_CH6", "request": 0},
                         {"signal": "CH2", "channel": "DMA2_CH6", "request": 0}]}
TIM6 = {"name": "TIM6", "dma_channels": [{"signal": "UP", "channel": "DMA1_CH1", "request": 7}]}
OTHERS = [{"name": "GPIOA"}, {"name": "DMA1"}, {"name": "I2C1"}, {"name": "USB_OTG_FS"}, {"name": "USB_OTG_HS"}]


def clean_part() -> dict:
    return part([USART1, TIM1, TIM6] + OTHERS)


class TypeMapPatch:
    """Replaces the uart map of TYPE_MAP with the two-argument map of the fixture type."""

    def setUp(self):
        self.saved = hc.TYPE_MAP
        hc.TYPE_MAP = tuple(UART_MAP if m.ptype == "uart" else m for m in hc.TYPE_MAP)

    def tearDown(self):
        hc.TYPE_MAP = self.saved


def report(parts: dict, c: hwdesc.Chip = None) -> hc.ChipReport:
    return hc.compare_chip(c or chip(), "fam.nfchip", types(), hc.data_chip(parts))


def lines(rep: hc.ChipReport) -> list:
    out = []
    for entry in rep.entries:
        if isinstance(entry, hc.Group):
            out += [(entry.title, str(line)) for line in entry.lines]
        else:
            out.append(("", str(entry)))
    return out


class HelperTests(unittest.TestCase):
    def test_part_pattern(self):
        self.assertEqual(hc.part_pattern("stm32f722xe"), "STM32F722?E.json")

    def test_ranges(self):
        self.assertEqual(hc.merge_ranges([(10, 20), (0, 10), (30, 40)]), ((0, 20), (30, 40)))
        self.assertEqual(hc.subtract_ranges([(0, 100)], [(10, 20), (50, 120)]), [(0, 10), (20, 50)])
        self.assertEqual(hc.subtract_ranges([(0, 100)], [(0, 100)]), [])

    def test_formats(self):
        self.assertEqual(hc.format_sectors([0x8000] * 4 + [0x20000] + [0x40000] * 3), "32K*4 128K 256K*3")
        self.assertEqual(hc.format_numbers([0, 1, 2, 3, 5, 7, 8]), "00-03 05 07-08")

    def test_type_map_matches_types(self):
        # The real map against the real peripheral types of the tree
        tree = hc.load_types()
        hc.validate_type_map(tree, [m.ptype for m in hc.TYPE_MAP] + list(hc.PORT_GROUP_TYPES))

    def test_type_map_missing_type(self):
        with self.assertRaisesRegex(hc.CheckError, r"\[check error\]: Missing map of peripheral type i2c"):
            hc.validate_type_map({"i2c": None}, ["i2c"])

    def test_type_map_missing_arg(self):
        # The real uart map has four args; the fixture type two
        with self.assertRaisesRegex(hc.CheckError, r"Unknown arg dma_rx of type uart in TYPE_MAP"):
            hc.validate_type_map(types(), ["uart"])


class DataTests(TypeMapPatch, unittest.TestCase):
    def test_instances(self):
        instances, empty, ignored = hc.data_instances(hc.data_chip({"P1": clean_part()}))
        self.assertEqual(sorted(instances), ["tim1_ch1", "tim1_ch2", "uart1", "usb_vcp"])
        self.assertEqual(empty, ["TIM6"])
        self.assertEqual(ignored, ["I2C1", "USB_OTG_HS"])

    def test_options(self):
        instances, _, _ = hc.data_instances(hc.data_chip({"P1": clean_part()}))
        self.assertEqual(instances["tim1_ch1"].options(), {
            hc.PinOption("pin", "a", 7, 1, True),
            hc.PinOption("pin", "a", 8, 1, False),
            hc.DmaOption("dma", 2, 6, 0),
        })
        # RTS is no signal of an argument
        self.assertEqual(instances["uart1"].options(), {
            hc.PinOption("pin_tx", "a", 9, 7, False),
            hc.DmaOption("dma_tx", 2, 7, 4),
        })

    def test_options_without_dma(self):
        # The driver receives by interrupt: the streams of the data are no options of dma_rx
        tmap = next(m for m in self.saved if m.ptype == "uart")
        usart = dict(USART1, dma_channels=USART1["dma_channels"] + [
            {"signal": "RX", "channel": "DMA2_CH2", "request": 4}])
        peripheral = hc.data_chip({"P1": part([usart])}).peripherals["USART1"]
        options = hc.DataInstance(tmap, peripheral, (("n", "1"),)).options()
        self.assertEqual({o for o in options if isinstance(o, hc.DmaOption)}, {hc.DmaOption("dma_tx", 2, 7, 4)})

    def test_union_over_parts(self):
        small = part([USART1], port_pins=pins("a"))
        big = part([dict(USART1, pins=[{"pin": "PB6", "signal": "TX", "af": 7}])], port_pins=pins("ab"))
        data = hc.data_chip({"P2": big, "P1": small})
        self.assertEqual(data.parts, ["P1", "P2"])
        self.assertEqual(sorted(data.ports), ["a", "b"])
        pins_tx = {(p.port, p.number) for p in data.peripherals["USART1"].pins if p.signal == "TX"}
        self.assertEqual(pins_tx, {("a", 9), ("b", 6)})

    def test_pin_without_af(self):
        data = hc.data_chip({"P1": part([{"name": "USB_OTG_FS", "pins": [{"pin": "PA9", "signal": "VBUS"}]}])})
        self.assertEqual(data.peripherals["USB_OTG_FS"].pins, set())

    def test_invalid_dma(self):
        bad = dict(USART1, dma_channels=[{"signal": "TX", "dmamux": "DMAMUX1"}])
        with self.assertRaisesRegex(hc.CheckError, r"\[check error\]: Invalid DMA request"):
            hc.data_chip({"P1": part([bad])})

    def test_layout(self):
        data = hc.data_chip({"P1": part([])})
        self.assertEqual(data.layouts, [hc.Layout(0x08000000, (0x4000,) * 4 + (0x10000,), ((0x20000000, 0x20040000),))])


class CompareTests(TypeMapPatch, unittest.TestCase):
    def test_clean(self):
        rep = report({"P1": clean_part()})
        # tim6_ch1 is the only difference: TIM6 has no channels
        self.assertEqual(rep.differences, 1)
        self.assertEqual(lines(rep), [
            ("", "- tim6_ch1: not in data"),
            ("", "~ tim1_ch2 TIM1: not described"),
            ("", "~ no instances: TIM6"),
            ("", "~ ignored: I2C1 USB_OTG_HS"),
        ])

    def test_option_differences(self):
        usart = dict(USART1, pins=[{"pin": "PA9", "signal": "TX", "af": 8}, {"pin": "PB6", "signal": "TX", "af": 7}],
                     dma_channels=[{"signal": "TX", "channel": "DMA2_CH7", "request": 4}])
        tim1 = dict(TIM1, pins=[{"pin": "PA7", "signal": "CH1", "af": 1}, {"pin": "PA8", "signal": "CH1", "af": 1}])
        rep = report({"P1": part([usart, tim1, TIM6] + OTHERS)})
        got = [l for l in lines(rep) if l[1][0] != "~"]
        # Instances in the order of the tables: by type name, then in the order of the description
        self.assertEqual(got, [
            ("tim1_ch1 TIM1", "- pin pin_a07 af=1 complementary=#true"),
            ("tim1_ch1 TIM1", "+ pin pin_a07 af=1"),
            ("", "- tim6_ch1: not in data"),
            ("uart1 USART1", "- pin_tx pin_a09 af=7"),
            ("uart1 USART1", "+ pin_tx pin_a09 af=8"),
            ("uart1 USART1", "+ pin_tx pin_b06 af=7"),
        ])
        self.assertEqual(rep.differences, 6)

    def test_dma_alternatives(self):
        # DMA2 stream 6 takes CH1 on request 0 and on request 6; the description holds one of them
        tim1 = dict(TIM1, dma_channels=TIM1["dma_channels"] + [{"signal": "CH1", "channel": "DMA2_CH6", "request": 6}])
        rep = report({"P1": part([USART1, tim1, TIM6] + OTHERS)})
        self.assertEqual(rep.differences, 1)  # tim6_ch1 only

    def test_dma_missing(self):
        tim1 = dict(TIM1, dma_channels=[{"signal": "CH1", "channel": "DMA2_CH3", "request": 6}])
        rep = report({"P1": part([USART1, tim1, TIM6] + OTHERS)})
        self.assertIn(("tim1_ch1 TIM1", "- dma dma_2_6 channel=0"), lines(rep))
        self.assertIn(("tim1_ch1 TIM1", "+ dma dma_2_3 channel=6"), lines(rep))

    def test_ports(self):
        rep = report({"P1": part([USART1, TIM1] + OTHERS, port_pins=pins("a") + pins("c", 8))})
        got = lines(rep)
        self.assertIn(("ports", "- port b"), got)
        self.assertIn(("ports", "+ port c"), got)
        self.assertIn(("gpio", "- port b"), got)
        self.assertIn(("gpio", "+ port c"), got)
        self.assertFalse([line for _, line in got if "port c: pins" in line])  # c is not a port of the chip

    def test_partial_port(self):
        """Pins that the data lacks, and pins that the description lacks, are differences; equal limits are none."""
        data = {"P1": part([USART1, TIM1] + OTHERS, port_pins=pins("a") + pins("b", 12))}
        whole = report({"P1": part([USART1, TIM1] + OTHERS)})
        self.assertFalse([line for title, line in lines(whole) if title == "ports"])

        rep = report(data)
        self.assertIn(("ports", "- port b: pins 12-15"), lines(rep))
        self.assertEqual(rep.differences, whole.differences + 1)

        def limited(members):
            text = CHIP.replace("with pin a b", f"with pin a\n    with pin b members={members}")
            return hc.compare_chip(chip(chip_text=text), "fam.nfchip", types(), hc.data_chip(data), ())

        self.assertEqual(limited(12).differences, whole.differences)
        self.assertIn(("ports", "+ port b: pins 10-11"), lines(limited(10)))

    def test_known_pins(self):
        known = (hc.KnownDataError(("fam1",), "ports", "- port b: pins 12-15", "reason"),)
        data = {"P1": part([USART1, TIM1, TIM6] + OTHERS, port_pins=pins("a") + pins("b", 12))}
        rep = hc.compare_chip(chip(), "fam.nfchip", types(), hc.data_chip(data), known)
        self.assertIn(("ports", "~ - port b: pins 12-15: known data error, reason"), lines(rep))
        self.assertFalse([line for _, line in lines(rep) if "not in data: - port" in line])

    def test_dma_streams(self):
        p = clean_part()
        p["cores"][0]["dma_channels"] = [{"name": f"DMA1_CH{s}"} for s in range(8)]
        rep = report({"P1": p})
        self.assertIn(("dma", "- dma_2_0"), lines(rep))

    def test_memory_mismatch(self):
        layouts = memory(sectors=((0x08000000, 0x20000, 0x8000),), ram=((0x20000000, 0x50000),))
        rep = report({"P1": part([USART1, TIM1, TIM6] + OTHERS, layouts=layouts)})
        mem = [l for t, l in lines(rep) if t == "memory"]
        self.assertEqual(mem, [
            '- flash origin=0x08000000 sectors="16K*4 64K"',
            '+ flash origin=0x08000000 sectors="32K*4"',
            "+ ram 0x20040000-0x20050000 (64K)",
        ])

    def test_memory_second_layout(self):
        # A chip with two layouts (single and dual bank) matches when the description equals either
        other = memory(sectors=((0x08000000, 0x20000, 0x8000),))
        rep = report({"P1": part([USART1, TIM1, TIM6] + OTHERS, layouts=other + memory())})
        self.assertNotIn("memory", [t for t, _ in lines(rep)])

    def test_variant(self):
        family = FAMILY.replace("uart uart1 USART1 0 {", "uart uart1 USART1 0 variant=x {")
        family = family.replace("    usb_vcp usb_vcp\n", "    uart uart1 USART1 0 variant=y {\n"
                                "        pin_tx pin_b06 af=7\n        dma_tx dma_2_7 channel=4\n    }\n"
                                "    usb_vcp usb_vcp\n")
        c = chip(family, CHIP.replace("with uart uart1", "with uart uart1=y"))
        rep = report({"P1": clean_part()}, c)
        self.assertIn(("uart1 USART1", "- pin_tx pin_b06 af=7"), lines(rep))
        self.assertIn(("uart1 USART1", "+ pin_tx pin_a09 af=7"), lines(rep))

    def test_known_data_error(self):
        usart = dict(USART1, dma_channels=USART1["dma_channels"] + [
            {"signal": "TX", "channel": "DMA2_CH6", "request": 9},
            {"signal": "TX", "channel": "DMA2_CH5", "request": 9},
        ])
        known = (
            hc.KnownDataError(("fam1",), "uart1", "+ dma_tx dma_2_6 channel=9", "reason"),
            hc.KnownDataError(("other",), "uart1", "+ dma_tx dma_2_5 channel=9", "other chip"),
        )
        rep = hc.compare_chip(chip(), "fam.nfchip", types(), hc.data_chip({"P1": part([usart, TIM1, TIM6] + OTHERS)}),
                              known)
        got = lines(rep)
        self.assertIn(("uart1 USART1", "~ + dma_tx dma_2_6 channel=9: known data error, reason"), got)
        self.assertIn(("uart1 USART1", "+ dma_tx dma_2_5 channel=9"), got)
        self.assertEqual(rep.differences, 2)  # dma_2_5 and tim6_ch1

    def test_known_data_error_not_in_data(self):
        known = (hc.KnownDataError(("fam1",), "uart1", "+ dma_tx dma_2_6 channel=9", "reason"),)
        rep = hc.compare_chip(chip(), "fam.nfchip", types(), hc.data_chip({"P1": clean_part()}), known)
        self.assertIn(("", "~ uart1: known data error not in data: + dma_tx dma_2_6 channel=9"), lines(rep))
        self.assertEqual(rep.differences, 1)

    def test_known_data_errors_of_the_tree(self):
        # Each entry names a difference line as the report writes it: pins of a port, or an option of the data
        option = r"\+ (pin\w* pin_[a-k][0-9]{2} af=[0-9]+|dma\w* dma_[12]_[0-7] channel=[0-9]+)"
        for k in hc.KNOWN_DATA_ERRORS:
            self.assertRegex(k.line, r"^[-+] port [a-k]: pins [-0-9 ]+$" if k.tag == "ports" else f"^{option}$")
            self.assertTrue(k.chips and k.reason)

    def test_render(self):
        rep = hc.ChipReport("fam1", "fam.nfchip", ("P1", "P2"), (
            hc.Group("uart1 USART1", (hc.Line(Mark.EXTRA, "pin_tx pin_a09 af=7"),)),
            hc.Line(Mark.INFO, "ignored: I2C1"),
        ))
        self.assertEqual(hc.render(rep), [
            "chip fam1 (fam.nfchip): P1 P2",
            "  uart1 USART1",
            "    - pin_tx pin_a09 af=7",
            "  ~ ignored: I2C1",
        ])


if __name__ == "__main__":
    unittest.main()
