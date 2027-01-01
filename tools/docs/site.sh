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

# Builds the documentation site with the report of the requirements, their tree
# and their changes: configures the build for the present commit and runs it.
#
# Usage: site.sh [OLDER [NINJA_ARGUMENT...]]
#
# OLDER is the version to compare the requirements with: the summary.kdl of a
# build of it, or a commit, whose states are then not compared. Without it, or
# with an empty text, the page of the changes says that there is none.

root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
source tools/requirements.sh

if [ ! -x assets/docs/venv/bin/properdocs ] || [ ! -f assets/docs/mermaid.min.js ]; then
    echo "[setup error]: Missing ProperDocs or Mermaid, run tools/docs/install.sh" >&2
    exit 1
fi

older=()
if [ -n "${1:-}" ]; then
    mkdir -p out/older
    summarize_version "$root" "$1" out/older/summary.kdl
    older=(-P older=out/older/summary.kdl)
fi
./configure.sh "${older[@]}"
ninja "${@:2}" site
echo "$root/out/site/index.html"
