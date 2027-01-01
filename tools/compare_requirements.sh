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

# Compares the requirements of two commits, or of one with the working tree:
# writes the report of the new ones with a section for the comparison.
#
# Usage: compare_requirements.sh OLD [NEW]
#
# A summary.kdl of a build in place of a commit brings the results of its tests.
#
# The page is out/requirements/comparison.html, with comparison-tree.html for the
# tree, and comparison.kdl beside it has the same as data. Commits are read by the tools of the working tree, and have no
# results of tests.

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: $(basename "$0") OLD [NEW]" >&2
    exit 2
fi

root=$(cd "$(dirname "$0")/.." && pwd)
tools="$root/builddef/lib/reqs"
out="$root/out/requirements"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Writes the summary of the directory $2, a copy of the repository or itself, to $1.kdl
summarize() {
    python3 "$tools/collect.py" --root "$2" --src "$2/design" --subproject nffw --out "$work/$1-master.kdl"
    python3 "$tools/verify.py" --master "$work/$1-master.kdl" --commit "$3" --out "$work/$1.kdl"
}

# Copies design/ of the commit $2 to the directory $1
extract() {
    mkdir "$work/$1"
    git -C "$root" archive "$2" design | tar -x -C "$work/$1"
}

# Writes the summary of $2, a commit or the file of a summary, to $1.kdl
load() {
    local commit

    if [ -f "$2" ]; then
        cp "$2" "$work/$1.kdl"
        return
    fi
    commit=$(git -C "$root" rev-parse --short --verify "$2^{commit}")
    extract "$1-tree" "$commit"
    summarize "$1" "$work/$1-tree" "$commit"
}

load old "$1"
if [ $# -eq 2 ]; then
    load new "$2"
else
    summarize new "$root" "working tree"
fi

python3 "$tools/compare.py" --old "$work/old.kdl" --new "$work/new.kdl" --out "$out/comparison.kdl"
python3 "$tools/report.py" --summary "$work/new.kdl" --comparison "$out/comparison.kdl" \
    --tree comparison-tree.html --out "$out/comparison.html"
python3 "$tools/tree.py" --summary "$work/new.kdl" --report comparison.html --out "$out/comparison-tree.html"
echo "$out/comparison.html"
