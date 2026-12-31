#!/bin/bash -e

# Builds the documentation site, a step of site.pbb. A warning is an error.
#
# Usage: site.sh PROPERDOCS MERMAID CONFIG DESIGN SITE STAMP

properdocs="$1"
mermaid="$2"
config="$3"
design="$4"
site="$5"
stamp="$6"

rm -f "$stamp"
unset PYTHONPATH

# Without --quiet, which would hide the warnings from --strict. The output is of interest after a failure only
if ! log=$("$properdocs" build --strict --clean -f "$config" 2>&1); then
    echo "$log" >&2
    exit 1
fi

cp "$mermaid" "$site/js/mermaid.min.js"
# Names the files and directories of design/, so that a new file causes a run
{
    printf '%s:' "$stamp"
    find "$(realpath "$design")" \( -type d -o -name '*.md' \) -printf ' %p'
    echo
} > "$stamp.d"
touch "$stamp"
