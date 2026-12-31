#!/bin/bash
#
# Make an executable that runs a Python test.
#
# Usage: pytest.sh -o OUTPUT -p PYTHONPATH... [-e NAME=VALUE]... TEST
#
# The unit tests of the build are executables that pass if they exit with 0.
# This wraps a Python test file as one: OUTPUT becomes a script that runs
# TEST with python3, with each PYTHONPATH, in the order given, in front of
# the module search path, and
# with each NAME set to VALUE in its environment. TEST, PYTHONPATH and the
# values are kept as given, so OUTPUT is to be run from the directory that
# this is run from, as the tests of the build are. Its arguments are passed on
# to TEST.

set -eu

usage() {
    echo "usage: $(basename "$0") -o OUTPUT -p PYTHONPATH... [-e NAME=VALUE]... TEST" >&2
    exit 2
}

output= pythonpath= env=
while getopts o:p:e: opt; do
    case $opt in
        o) output=$OPTARG ;;
        p) pythonpath="${pythonpath:+$pythonpath:}$OPTARG" ;;
        e) env="$env${OPTARG%%=*}=\"${OPTARG#*=}\" " ;;
        *) usage ;;
    esac
done
shift $((OPTIND - 1))
[ -n "$output" ] && [ -n "$pythonpath" ] && [ $# -eq 1 ] || usage

mkdir -p "$(dirname "$output")"
cat > "$output" <<SCRIPT
#!/bin/sh
${env}PYTHONPATH="$pythonpath\${PYTHONPATH:+:\$PYTHONPATH}" exec python3 "$1" "\$@"
SCRIPT
chmod +x "$output"
