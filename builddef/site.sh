#!/bin/bash -e

# Builds the documentation site, a step of site.pbb. A warning is an error.
#
# Usage: site.sh PROPERDOCS MERMAID CONFIG SITE STAMP

properdocs="$1"
mermaid="$2"
config="$3"
site="$4"
stamp="$5"

rm -f "$stamp"
unset PYTHONPATH

# Without --quiet, which would hide the warnings from --strict. The output is of interest after a failure only
if ! log=$("$properdocs" build --strict --clean -f "$config" 2>&1); then
    echo "$log" >&2
    exit 1
fi

cp "$mermaid" "$site/js/mermaid.min.js"
touch "$stamp"
