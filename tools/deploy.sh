#!/bin/bash

# Builds a deployment and flashes it: out/<name>/flash.hex, the program and the
# image of the internal disk, as built by pb. The argument is the directory of
# the deployment, deployments/<name>, or its name. An STM32 is flashed over
# ST-LINK, an nRF52840 over J-Link (tools/flash_nrf52.py). ST_SERIAL or
# PROBE_SERIAL selects the ST-LINK or the J-Link by its serial number when
# several are connected.

set -e

NAME=$(basename "$1")

cd "$(dirname "$0")/.."

if [ -z "$NAME" ] || [ ! -f "deployments/$NAME/$NAME.pbb" ]; then
    echo "[usage error]: Unknown deployment '$1', expected deployments/<name>" >&2
    exit 1
fi

./configure.sh
ninja "out/$NAME/flash.hex"

if grep -q '^ *target = "nrf52840";' "deployments/$NAME/$NAME.pbb"; then
    exec python3 -I tools/flash_nrf52.py "out/$NAME/flash.hex"
fi

# Connect under reset: the flash loader of st-flash faults on the STM32F746 when
# the firmware is running.
st-flash ${ST_SERIAL:+--serial $ST_SERIAL} --connect-under-reset --reset \
    --format ihex write "out/$NAME/flash.hex"

# The reset of st-flash leaves C_DEBUGEN set in DHCSR and VC_CORERESET in
# DEMCR, which only a power-on reset clears, so the next software reset
# halts the core at the reset vector (RM0431 34.10: halt on reset needs
# both). A hot-plug session ends by writing DHCSR without C_DEBUGEN; its
# read halts the core for a moment.
st-flash ${ST_SERIAL:+--serial $ST_SERIAL} --hot-plug read /dev/null 0xe000edf0 4
