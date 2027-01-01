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
Compares what the firmware reports over NFCP CAP with the module descriptions, on
the native firmware: those on its internal disk, /int/modules/, and those of its
catalog. One build makes all of them from the same files, so a difference is an
error of a generator, of the build or of CAP.

Run from the root of the repository, after a build, with:
    python3 -I tools/cap_tests.py
"""

import os
import re
import struct
import sys
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
sys.path.insert(0, os.path.join(TOOLS, "..", "builddef", "lib", "moddesc"))
sys.path.insert(0, os.path.join(TOOLS, "..", "builddef", "lib"))
import moddesc  # noqa: E402
import nfcp_check  # noqa: E402
import sim_tests  # noqa: E402

CATALOG = os.path.join(sim_tests.ROOT, "out", "native-sim", "catalog")
INT = "/int/modules"
UNITS = "units.nfunits"

GET_INFO, GET_MODULE = 0, 3
INFO, ARGUMENT, OUTPUT = range(3)

# Sections 8.1 to 8.3 of docs/nfcp-specification.md, not the names of the C code: the numbers are part of the protocol.
# A string has no subtype, "-" in moddesc.py
VALUE_TYPES = {1: "float", 2: "bool", 3: "int", 4: "arming", 5: "heartbeat",
               **{0x80 + size: f"float[{size}]" for size in range(2, 17)}}
SUBTYPES = {
    "peripheral": {0: "any", 1: "gpio", 2: "serial", 3: "pwm", 4: "spi"},
    "scheduler": {0: "in", 1: "out"},
    "link": VALUE_TYPES,
    "string": {0: "-"},
    "const": VALUE_TYPES,
}
KINDS = dict(enumerate(SUBTYPES))
MODES = {0: "normal", 1: "optional", 2: "list", 3: "list_nonempty"}


def reported_modules(link):
    """Returns {name: (arguments, outputs)} of CAP, in the form of described_modules()."""
    def get(number, field, index):
        reference = struct.pack(">HBH", number, field, index)
        rsp = link.request(nfcp_check.CAP, GET_MODULE, reference)
        assert rsp[:5] == reference, rsp
        return rsp[5:]

    count = struct.unpack(">3H", link.request(nfcp_check.CAP, GET_INFO)[:6])[2]
    found = {}
    for number in range(count):
        info = get(number, INFO, 0)
        args, outputs = struct.unpack(">2H", info[:4])
        arguments = []
        for index in range(args):
            mode, kind, subtype, *name = get(number, ARGUMENT, index)
            kind = KINDS[kind]
            arguments.append((bytes(name).decode(), MODES[mode], kind, SUBTYPES[kind][subtype]))
        fields = [get(number, OUTPUT, index) for index in range(outputs)]
        found[info[4:].decode()] = arguments, [(field[1:].decode(), VALUE_TYPES[field[0]]) for field in fields]
        # One more of each has no content
        assert not get(number, ARGUMENT, args) and not get(number, OUTPUT, outputs)
    assert len(found) == count and not get(count, INFO, 0)
    return found


def described_modules(files):
    """Returns {name: (arguments, outputs)} of the descriptions, {file name: text}."""
    units = moddesc.parse_units(UNITS, files[UNITS])
    modules = [module for name, text in files.items() if name.endswith(".nfmod")
               for module in moddesc.parse_description(name, text, units)]
    return {module.name: ([tuple(arg.sig) for arg in module.args], [tuple(output.sig) for output in module.outputs])
            for module in modules}


class CapTest(sim_tests.InteractiveTest):
    # The tests of the base class run in sim_tests.py
    for name in dir(sim_tests.InteractiveTest):
        if name.startswith("test_"):
            locals()[name] = None
    del name

    def test_modules(self):
        self.maxDiff = None
        self.start()
        link = self.link()
        files = {name: nfcp_check.read_file(link, f"{INT}/{name}", size).decode()
                 for name, _, size in nfcp_check.list_dir(link, INT)}

        # The mark that the files on /int are of this firmware
        identity = nfcp_check.session_identity(link.info)
        self.assertEqual(files.pop("build.id"), identity["build_id"].hex() + "\n")
        catalog = {}
        for directory in (CATALOG, os.path.join(CATALOG, "modules")):
            for name in os.listdir(directory):
                if name == UNITS or name.endswith(".nfmod"):
                    with open(os.path.join(directory, name), encoding="utf-8") as file:
                        catalog[name] = file.read()
        self.assertEqual(files, catalog)
        with open(os.path.join(CATALOG, "catalog.nfcat"), encoding="utf-8") as file:
            self.assertEqual(re.search(r'build-id="(\w+)"', file.read())[1], identity["build_id"].hex())

        reported = reported_modules(link)
        self.assertGreater(len(reported), 50)
        self.assertEqual(reported, described_modules(files))
        # The numbers of the modules follow the names
        self.assertEqual(list(reported), sorted(reported))

        kinds = {argument[1:] for arguments, _ in reported.values() for argument in arguments}
        print(f"{len(reported)} modules, {len(kinds)} combinations of mode, kind and type")


if __name__ == "__main__":
    unittest.main()
