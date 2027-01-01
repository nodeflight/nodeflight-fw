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

# Functions to read the requirements of a version, sourced by compare_requirements.sh
# and docs/site.sh. They read git, which no tool of the build does.

# Writes the verification summary of the design/ in the directory $2 to $3.
# $1 is the repository with the tools, and $4 the name of the version. The
# summary has no results of tests.
summarize_design() {
    local tools="$1/builddef/lib/reqs" master

    master=$(mktemp)
    python3 "$tools/collect.py" --root "$2" --src "$2/design" --subproject nffw --out "$master" &&
        python3 "$tools/verify.py" --master "$master" --commit "$4" --out "$3" || {
        rm -f "$master"* "$3"
        return 1
    }
    rm -f "$master"*
}

# Writes the verification summary of the version $2 to $3: a copy of the file
# $2, or what the tools of the repository $1 read in the commit $2.
summarize_version() {
    local commit tree

    if [ -f "$2" ]; then
        cp "$2" "$3"
        return
    fi
    if ! commit=$(git -C "$1" rev-parse --verify --quiet "$2^{commit}"); then
        echo "[usage error]: Unknown commit or file: $2" >&2
        return 1
    fi
    if ! git -C "$1" cat-file -e "$commit:design" 2>/dev/null; then
        # Before the first requirement
        echo "summary format=1 commit=\"$commit\"" > "$3"
        return
    fi
    tree=$(mktemp -d)
    git -C "$1" archive "$commit" design | tar -x -C "$tree" && summarize_design "$1" "$tree" "$3" "$commit" || {
        rm -rf "$tree"
        return 1
    }
    rm -rf "$tree"
}
