#!/bin/bash
#
# Make an executable that runs a file of test scenarios.
#
# Usage: scenarios.sh -o OUTPUT BEHAVE DIRECTORY TOOLS FEATURE [OPTION]
#
# The tests of the build are executables that pass if they exit with 0. OUTPUT
# becomes a script that runs FEATURE, a file below DIRECTORY, with BEHAVE, and
# prints the log of DIRECTORY/review_log.py. TOOLS is a directory from which the
# steps import. OPTION is one more argument of BEHAVE. The paths are kept as given, so OUTPUT is to be run from the
# directory that this is run from. It ignores its arguments.

set -eu

{ [ $# -eq 6 ] || [ $# -eq 7 ]; } && [ "$1" = -o ] || { echo "usage: $(basename "$0") -o OUTPUT BEHAVE DIRECTORY TOOLS FEATURE [OPTION]" >&2; exit 2; }

mkdir -p "$(dirname "$2")"
cat > "$2" <<SCRIPT
#!/bin/sh
PYTHONDONTWRITEBYTECODE=1 PYTHONPATH="$4:$5" exec "$3" --no-color --no-summary --no-capture -f review_log:ReviewLog ${7:+"$7" }"$6"
SCRIPT
chmod +x "$2"
