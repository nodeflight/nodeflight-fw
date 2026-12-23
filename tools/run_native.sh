#!/bin/bash

# Builds and runs nodeflight on the build machine: the program of the target
# native, with out/native/l1conf.img, the image of the internal disk of
# deployments/native, as built by pb. Arguments are passed on to the program.

set -e

cd "$(dirname "$0")/.."

PROGRAM=out/native/nodeflight
L1CONF_IMG=out/native/l1conf.img

./configure.sh
ninja $PROGRAM $L1CONF_IMG

NODEFLIGHT_L1CONF=$L1CONF_IMG exec $PROGRAM "$@"
