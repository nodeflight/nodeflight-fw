#!/bin/sh
#
# Makes an executable that runs a test program with a time limit.
#
# Usage: testlimit.sh OUTPUT SECONDS PROGRAM
#
# The test report takes executables without arguments. The paths are kept as
# given, so OUTPUT is to be run from the directory that this is run from. Its
# arguments are passed on to PROGRAM.

set -eu

mkdir -p "$(dirname "$1")"
cat > "$1" <<SCRIPT
#!/bin/sh
exec python3 -I "$(dirname "$0")/testlimit.py" "$2" "$3" "\$@"
SCRIPT
chmod +x "$1"
