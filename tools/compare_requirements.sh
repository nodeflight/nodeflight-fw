#!/bin/bash -e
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

# Compares the requirements of two versions, or of one with the working tree.
#
# Usage: compare_requirements.sh OLD [NEW]
#
# A version is a commit, or the summary.kdl of a build, which has the results of
# its tests. Commits are read by the tools of the working tree, and have none.
#
# Writes to out/requirements/comparison/: changes.html, the changes, with
# report.html and tree.html of the new version, and changes.kdl with the same as
# data. tools/docs/site.sh shows the changes in the documentation site.

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: $(basename "$0") OLD [NEW]" >&2
    exit 2
fi

root=$(cd "$(dirname "$0")/.." && pwd)
source "$root/tools/requirements.sh"
tools="$root/builddef/lib/reqs"
out="$root/out/requirements/comparison"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

summarize_version "$root" "$1" "$work/old.kdl"
if [ $# -eq 2 ]; then
    summarize_version "$root" "$2" "$work/new.kdl"
else
    summarize_design "$root" "$root" "$work/new.kdl" "working tree"
fi

mkdir -p "$out"
python3 "$tools/compare.py" --old "$work/old.kdl" --new "$work/new.kdl" --out "$out/changes.kdl"
python3 "$tools/changes.py" --summary "$work/new.kdl" --comparison "$out/changes.kdl" --out "$out/changes.html"
python3 "$tools/report.py" --summary "$work/new.kdl" --out "$out/report.html"
python3 "$tools/tree.py" --summary "$work/new.kdl" --out "$out/tree.html"
echo "$out/changes.html"
