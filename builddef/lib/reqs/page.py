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
"""The frame and the style that the pages of the requirements share.

A page needs no network. Links open the other pages, which are beside it. In the
documentation site, it has the menu of the site, see docs_hook.py.
"""

from __future__ import annotations

import os
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from view import Summary, count, esc  # noqa: E402

# The names of the pages in their directory
REPORT = "report.html"
TREE = "tree.html"
CHANGES = "changes.html"
TITLES = {REPORT: "Report", TREE: "Tree of the requirements", CHANGES: "Changes"}

LIGHT = """--bg:#fff;--ink:#1d2733;--soft:#5b6875;--line:#d9dfe5;--fill:#2a6fb5;--track:#e8edf2;
--top:#b8962e;--des:#4f81b8;--low:#5b9a6c;--bad:#a8321f;--warn:#8a5a00;--good:#2f6d3f"""
# The style of a page that stands alone. The site has its own frame and no dark colours
FRAME = f":root{{{LIGHT}}}" + """
@media(prefers-color-scheme:dark){:root{--bg:#14181d;--ink:#e4e9ee;--soft:#9aa7b4;--line:#323b45;
--fill:#5b9bdc;--track:#29313a;--top:#d3b04a;--des:#7ba7d6;--low:#7dbb8d;--bad:#f0917f;
--warn:#e0b060;--good:#86c998}}
body{margin:0 auto;max-width:60rem;padding:1.5rem 1rem 4rem;background:var(--bg);color:var(--ink);
font:15px/1.5 system-ui,sans-serif}
"""
CSS = """
h1{font-size:1.6rem;margin:0 0 .3rem}
h2{font-size:1.25rem;margin:2.4rem 0 .5rem;padding-top:.8rem;border-top:1px solid var(--line)}
h3{font-size:1rem;margin:1.3rem 0 .4rem}
p{margin:.4rem 0}small,.note,.label,.none{color:var(--soft)}.note,.label{font-size:.88rem}
a{color:var(--fill)}label{margin-right:1rem}code{font-size:.86rem}
table{border-collapse:collapse;width:100%}
th{text-align:left;color:var(--soft);font-weight:500}
td,th{padding:.35rem .6rem .35rem 0;border-bottom:1px solid var(--line);vertical-align:top}
.name{min-width:17rem}.name small{display:block}.wide{padding-top:.7rem;width:100%}
.num{white-space:nowrap;text-align:right;font-variant-numeric:tabular-nums}
.bar{height:10px;border-radius:4px;background:var(--track);overflow:hidden}
.bar i{display:block;height:100%;background:var(--fill)}
.note{margin-top:.4rem;margin-bottom:.4rem}details{margin:.15rem 0}details>*:not(summary){margin-left:1.2rem}
summary{cursor:pointer;padding:.15rem 0}
section{margin:.8rem 0;padding-top:.5rem;border-top:1px solid var(--line)}section p{margin:.2rem 0}section .note{margin-top:.2rem;margin-bottom:.2rem}
summary b,li b,td b,section b{font-weight:600;font-size:.82rem;white-space:nowrap}.note b{white-space:normal}
b.open,p.open,b.outdated{color:var(--warn)}b.failed,td.failed{color:var(--bad)}b.verified{color:var(--good)}
details:target>summary{background:var(--track)}
details.log{margin:0}details.log>summary{padding:0}
.scenario{margin:.5rem 0 .2rem;padding:.6rem .8rem;border-left:3px solid var(--fill);background:var(--track);
color:var(--ink);font-size:.82rem;line-height:1.45;white-space:pre-wrap;overflow-wrap:anywhere}
details.log>pre{max-height:24rem;margin:.3rem 0 .6rem 1.2rem;padding:.5rem .7rem;overflow:auto;background:var(--track);
color:var(--ink);font-size:.8rem;line-height:1.4;white-space:pre-wrap;overflow-wrap:anywhere}
@media(max-width:40rem){.name{min-width:0}.wide{display:none}}
"""


# A link to an item opens the items around it, also when the address already names it
REVEAL = """
function reveal(){const t=document.getElementById(decodeURIComponent(location.hash.slice(1)));
if(!t)return;
for(let d=t;d;d=d.parentElement)if(d.tagName==='DETAILS')d.open=true;
t.scrollIntoView()}
addEventListener('hashchange',reveal);
addEventListener('click',e=>{const a=e.target.closest('a');if(a&&a.hash&&a.hash===location.hash)setTimeout(reveal)});
"""


def embedded(page: str) -> str:
    """Returns the content of a page of document() for a page of the site, where its style is only for itself."""
    style = page.split("<style>")[2].split("</style>")[0]
    body = page.split("<body>", 1)[1].rsplit("</body>", 1)[0]
    # The theme draws a box around each note, and centres the cells of a table
    theme = ".note{padding:0;background:none}& table td{vertical-align:top!important}& label{display:inline}"
    return f'<style>.nfpage{{{LIGHT};font-size:15px;line-height:1.5;color:var(--ink);{theme}{style}}}</style>\n<div class="nfpage">{body}</div>'


def document(name: str, title: str, summary: Summary, body: str, style: str = "", script: str = "") -> str:
    """Returns a page with the commit and the numbers of the summary and links to the other pages below its title.
    `name` is the one of the page itself."""
    links = " · ".join(f'<a href="{other}">{text}</a>' for other, text in TITLES.items() if other != name)
    parts = len({r.part for r in summary.requirements})
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width">
<title>{title}</title>
<style>{FRAME}</style>
<style>{CSS}{style}</style>
</head>
<body>
<h1>{title}</h1>
<p>Commit <code>{esc(summary.commit)}</code>. {count(len(summary.requirements), "requirement")}
on {count(parts, "part")},
{count(len(summary.decisions), "design decision")}.</p>
<p>{summary.board_runs()}</p>
<p>{links}</p>
{body}
<script>{REVEAL}{script}</script>
</body>
</html>
"""
