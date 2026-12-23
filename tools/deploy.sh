#!/bin/bash

# Builds a deployment and flashes it over ST-LINK: out/<name>/flash.hex, the
# program and the image of the internal disk, as built by pb. The argument
# is the directory of the deployment, deployments/<name>, or its name.
# ST_SERIAL selects the ST-LINK by its serial number when several are
# connected.

set -e

NAME=$(basename "$1")

cd "$(dirname "$0")/.."

if [ -z "$NAME" ] || [ ! -f "deployments/$NAME/$NAME.pbb" ]; then
    echo "[usage error]: Unknown deployment '$1', expected deployments/<name>" >&2
    exit 1
fi

./configure.sh
ninja "out/$NAME/flash.hex"

# Connect under reset: the flash loader of st-flash faults on the STM32F746 when
# the firmware is running.
st-flash ${ST_SERIAL:+--serial $ST_SERIAL} --connect-under-reset --reset \
    --format ihex write "out/$NAME/flash.hex"
