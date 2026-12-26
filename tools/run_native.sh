#!/bin/bash

# Builds and runs nodeflight on the build machine: the program of the target
# native, with the image of the internal disk of a deployment of that target,
# as built by pb. Other arguments are passed on to the program, and so are
# the environment variables that it reads (docs/simulation.md).
#
#   run_native.sh [-d <deployment>] [<argument>...]
#
#   -d  The directory in deployments/, native by default

set -e

DEPLOYMENT=native
if [ "$1" = -d ]; then
    if [ -z "$2" ]; then
        echo "[usage error]: Missing deployment of -d" >&2
        exit 1
    fi
    DEPLOYMENT=$2
    shift 2
fi

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PROGRAM=out/native/nodeflight
L1CONF_IMG=out/$DEPLOYMENT/l1conf.img

# The program keeps the directory of the caller, to which the paths in its
# environment variables refer. The build writes to the standard error, so
# the standard output has the log of the program only
(cd "$ROOT" && ./configure.sh && ninja $PROGRAM "$L1CONF_IMG") >&2

NODEFLIGHT_L1CONF="$ROOT/$L1CONF_IMG" exec "$ROOT/$PROGRAM" "$@"
