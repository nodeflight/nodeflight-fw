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
Tests for changes.py: the kinds of changes, the states and the pages without them.

Run with:
    python3 -I builddef/lib/reqs/changes_tests.py
"""

import os
import re
import subprocess
import sys
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from changes import Changes  # noqa: E402
from compare_tests import MASTER, PASSED, compare, summary  # noqa: E402
from kdl import format_nodes  # noqa: E402
from page import embedded  # noqa: E402
from report_tests import Balance  # noqa: E402
from verify import Environment, Evidence  # noqa: E402

NEW = MASTER.replace("nffw-a-1 rev=1", "nffw-a-1 rev=2").replace("Old words", "New <words>")
LOWER = 'requirement nffwl-b-2 rev=1 part=low at="l.md:9" chapter="" {\n    title "More"\n    text "Added text"\n}\n'


def page(new=NEW, old=MASTER, before=PASSED, after=PASSED):
    return Changes(summary(new, after), compare(new, old, before, after)).page()


class TestPage(unittest.TestCase):
    def numbers(self, text):
        """Returns the rows of the table at the top."""
        table = text[text.index('<table class="overview">'):text.index("</table>")]
        return {re.sub("<.*?>", "", title): int(number) for title, number in
                re.findall(r'<tr><td>(.*?)</td><td class="num[^"]*">(\d+)</td></tr>', table)}

    def test_html(self):
        for text in (page(), page(MASTER + LOWER), page(MASTER), page(before=None)):
            parser = Balance()
            parser.feed(text)
            self.assertEqual(parser.stack, [])
            ids = re.findall(r' id="([^"]+)"', text)
            self.assertEqual(len(ids), len(set(ids)))
            for target in re.findall(r'href="#([^"]+)"', text):
                self.assertIn(target, ids)
            self.assertEqual(re.findall(r"src=|url\(|<link|@import|https?:", text), [])

    def test_new_revision(self):
        text = page()
        self.assertEqual(self.numbers(text), {"New": 0, "Changed": 1, "Removed": 0, "State changed": 1})
        self.assertIn("From <code>old</code> to <code>new</code>", text)
        self.assertIn('<a href="tree.html#nffw-a-1"><code>nffw-a-1</code></a> @1 → @2 <strong>First</strong>', text)
        self.assertIn('<tr><th>Text</th><td class="side">Old words</td><td class="side">New &lt;words&gt;</td></tr>', text)
        self.assertIn("Not checked for the new revision: <code>nffwd-des-1</code>, <code>case_1</code>", text)

    def test_added_and_removed_have_their_text(self):
        for new, old, name in ((MASTER + LOWER, MASTER, "New"), (MASTER, MASTER + LOWER, "Removed")):
            with self.subTest(name=name):
                text = page(new, old)
                self.assertEqual(self.numbers(text)[name], 1)
                self.assertIn(f">{name}: 1</h2>", text)
                self.assertIn("<p>Added text</p>", text)
        # A removed one has no place in the tree
        self.assertNotIn("tree.html#nffwl-b-2", text)

    def test_text_without_a_new_revision(self):
        text = page(MASTER.replace("Old words", "New words"))
        self.assertEqual(self.numbers(text)["Changed without a new revision"], 1)
        self.assertIn('<h2 id="unrevised" class="open">', text)

    def test_verification_is_readable(self):
        text = page(MASTER.replace('test "Try" on=computer', 'test "Try" on=board'))
        self.assertIn('<td class="side">Test on computer: Try</td><td class="side">Test on board: Try</td>', text)

    def test_worse_states_are_first(self):
        fails = {"nffw-a-1": PASSED["nffw-a-1"],
                 "nffwl-b-1": [Evidence("c", "fail", Environment("computer"), 1, "t.c:2")]}
        was = {"nffwl-b-1": [Evidence("c", "pass", Environment("computer"), 1, "t.c:2")]}
        text = page(MASTER, before=was, after=fails)
        rows = re.findall(r"<tr><td><a [^>]*><code>(.*?)</code></a> .*?</td><td>(.*?)</td><td>→ <b class=\"(.*?)\">", text)
        self.assertEqual(rows, [("nffwl-b-1", "verified", "failed"), ("nffw-a-1", "open", "verified")])

    def test_states_need_results_of_both(self):
        for before, after in ((None, PASSED), (PASSED, None)):
            text = page(before=before, after=after)
            self.assertNotIn("State changed", text)
            self.assertIn("Not compared: one of the two versions has no results of tests", text)
            self.assertEqual(self.numbers(text)["Changed"], 1)

    def test_nothing_changed(self):
        text = page(MASTER)
        self.assertEqual(set(self.numbers(text).values()), {0})
        self.assertIn("No change", text)

    def test_first_version_with_requirements(self):
        text = page(MASTER, old="master format=1\n")
        self.assertIn("The older version has no requirements.", text)
        self.assertNotIn("nffw-a-1", text)

    def test_part_of_the_site(self):
        """The style is only for the content, which has no frame of its own."""
        text = embedded(page())
        self.assertTrue(text.startswith("<style>.nfpage{"))
        self.assertEqual(text.count("<style>"), 1)
        for word in ("<body", "<html", ":root", "max-width:60rem"):
            self.assertNotIn(word, text)
        self.assertIn("<h1>Changes of the requirements</h1>", text)
        self.assertIn("function reveal()", text)


class TestProgram(unittest.TestCase):
    def test_without_a_comparison(self):
        with tempfile.TemporaryDirectory() as directory:
            source, out = os.path.join(directory, "summary.kdl"), os.path.join(directory, "changes.html")
            with open(source, "w", encoding="utf-8") as f:
                f.write(format_nodes(summary()))
            command = [sys.executable, "-I", os.path.join(_HERE, "changes.py"), "--summary", source, "--out", out]
            process = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual((process.returncode, process.stderr), (0, ""))
            with open(out, encoding="utf-8") as f:
                self.assertIn("No older version was given to compare with.", f.read())


if __name__ == "__main__":
    unittest.main()
