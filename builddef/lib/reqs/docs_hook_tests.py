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
Tests for docs_hook.py: the items in place of the blocks of a page. They need no
ProperDocs, which the build of the site runs with the same code.

Run with:
    python3 -I builddef/lib/reqs/docs_hook_tests.py
"""

import os
import re
import sys
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from collect import Collector  # noqa: E402
from docs_hook import _LINK_TO_DESIGN, _LINK_TO_DOCS, DocError, Pages  # noqa: E402
from verify import Environment, Evidence, ProgramEvidence, Verifier  # noqa: E402
from view import Summary  # noqa: E402

SYSTEM = """\
# System

```kdl {nfreq}
part product prefix=nffw
```

Text before.

```kdl {nfreq}
requirement a-1 rev=1 {
    title "First <b>"
    text "Shall."
    need "Wish" from="x#1"
    test on=computer
}
removed a-2
```

Text after.
"""

DESIGN = """\
```kdl {nfreq}
part product prefix=nffwd
use-case uc-1 rev=1 {
    title "Case"
    actor "Integrator"
    goal "Done"
    serves "nffw-a-1@1"
}
design des-1 rev=1 {
    title "Decision"
    text "Because."
    meets "nffw-a-1@1"
    open "Limit"
}
```
"""

LOW = """\
```kdl {nfreq}
part low in=product prefix=nffwl
requirement b-1 rev=1 {
    title "Lower"
    text "Shall too."
    derived "nffwd-des-1@1" { reason "Follows"; }
    test on=computer
    open "Range"
}
```
"""

FILES = {"design/system.md": SYSTEM, "design/design.md": DESIGN, "design/low.md": LOW}


def pages(evidence=None):
    collector = Collector("nffw")
    for path, text in FILES.items():
        collector.add_file(path, text)
    collector.check()
    summary = Summary(Verifier(collector.master(), evidence or {}).summary("abc"))
    out = Pages(summary)
    for path, text in FILES.items():
        out.add(path, text)
    return out


def show(path, evidence=None):
    return pages(evidence).markdown(path, FILES[path], lambda target: f"to/{target}")


class TestPages(unittest.TestCase):
    def test_text_around_the_blocks_stays(self):
        text = show("design/system.md")
        self.assertTrue(text.startswith("# System\n\n"))
        self.assertIn("\n\nText before.\n\n", text)
        self.assertTrue(text.endswith("\n\nText after.\n"))
        self.assertNotIn("```", text)

    def test_html_has_no_empty_line(self):
        # An empty line inside of an element lets Markdown take the rest as text
        for path in FILES:
            for block in re.findall(r'<div class="nfreq">.*?\n</div>\n\n', show(path) + "\n\n", re.S):
                self.assertNotIn("\n\n", block.rstrip("\n"))

    def test_requirement(self):
        text = show("design/system.md")
        self.assertIn('id="nffw-a-1"', text)
        self.assertIn("First &lt;b&gt;", text)
        self.assertIn("○ not verified", text)
        self.assertIn("Need: “Wish” x#1", text)
        self.assertIn('Met by <a href="to/design/design.md#nffwd-des-1" title="Decision">', text)
        self.assertIn('Below it: <a href="to/design/low.md#nffwl-b-1" title="Lower">', text)
        self.assertIn("Removed: <code>nffw-a-2</code>", text)

    def test_state_comes_from_the_evidence(self):
        evidence = {"nffwl-b-1": [Evidence("case_1", "pass", Environment("computer"), 1, "t.c:1")]}
        text = show("design/low.md", evidence)
        self.assertIn("✓ verified", text)
        self.assertIn("△ not finished: gap in the design", text)
        self.assertIn("Test case on computer <code>case_1</code>", text)

    def test_program_has_its_number_of_cases(self):
        evidence = {"nffwl-b-1": [ProgramEvidence("a_test", "pass", Environment("computer"), 1, "t.c:1", count=7)]}
        self.assertIn("All 7 cases on computer of <code>a_test</code>", show("design/low.md", evidence))

    def test_source_has_its_reason(self):
        text = show("design/low.md")
        self.assertIn("Derived from <a", text)
        self.assertIn("Decision. Reason: Follows", text)

    def test_decision_and_use_case(self):
        text = show("design/design.md")
        self.assertIn("<p>Because.</p>", text)
        self.assertIn("<p>Done</p>", text)
        self.assertIn("△ open point", text)
        self.assertIn("Open: Limit", text)
        self.assertIn('Meets <a href="to/design/system.md#nffw-a-1"', text)
        self.assertIn('Leads to <a href="to/design/low.md#nffwl-b-1"', text)

    def test_link_in_the_same_page(self):
        self.assertIn('href="to/design/system.md#nffw-a-1"', show("design/design.md"))
        some = pages()
        some.places["nffw-a-1"] = "design/design.md"
        self.assertIn('href="#nffw-a-1"', some.markdown("design/design.md", DESIGN, str))

    def test_item_that_the_summary_does_not_have(self):
        with self.assertRaises(DocError) as cm:
            pages().markdown("design/system.md", SYSTEM.replace("a-1 rev=1", "a-1 rev=2"), str)
        self.assertIn("Missing in summary: nffw-a-1@2", str(cm.exception))


class TestLinks(unittest.TestCase):
    def test_docs_is_the_root_of_the_site(self):
        for text, expected in (
            ("[a](../docs/b.md#c)", "[a](../b.md#c)"),
            ("[a](../../docs/b.md)", "[a](../../b.md)"),
            ("[a](design.md) docs/b.md", "[a](design.md) docs/b.md"),
        ):
            self.assertEqual(_LINK_TO_DOCS.sub(r"\1", text), expected)
        for text, expected in (
            ("[a](../design/b.md#c)", "[a](design/b.md#c)"),
            ("[a](../../design/b.md)", "[a](../design/b.md)"),
        ):
            self.assertEqual(_LINK_TO_DESIGN.sub(r"\1design/", text), expected)


if __name__ == "__main__":
    unittest.main()
