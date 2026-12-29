#!/bin/bash

# Builds a deployment and flashes it: out/<name>/flash.hex, the program and the
# image of the internal disk, as built by pb. Also builds the catalog of the
# deployment, out/<name>/catalog/, for the host tools. The argument is the
# directory of the deployment, deployments/<name>, or its name. An STM32 is
# flashed over ST-LINK (tools/flash_stm32.py), an nRF52840 over J-Link
# (tools/flash_nrf52.py), both with OpenOCD. ST_SERIAL or
# PROBE_SERIAL selects the ST-LINK or the J-Link by its serial number when
# several are connected. Any other target is refused before the build.

set -e

NAME=$(basename "$1")

cd "$(dirname "$0")/.."

if [ -z "$NAME" ] || [ ! -f "deployments/$NAME/$NAME.pbb" ]; then
    echo "[usage error]: Unknown deployment '$1', expected deployments/<name>" >&2
    exit 1
fi

TARGET=$(sed -n 's/^ *target = "\(.*\)";.*/\1/p' "deployments/$NAME/$NAME.pbb")
case "$TARGET" in
    stm32* | nrf52840) ;;
    rp235*)
        echo "[usage error]: No flashing of $TARGET, see docs/pico2.md" >&2
        exit 1
        ;;
    *)
        echo "[usage error]: No flashing of target '$TARGET'" >&2
        exit 1
        ;;
esac

./configure.sh
ninja "out/$NAME/flash.hex" "out/$NAME/catalog/catalog.nfcat"

if [ "$TARGET" = nrf52840 ]; then
    exec python3 -I tools/flash_nrf52.py "out/$NAME/flash.hex"
fi

exec python3 -I tools/flash_stm32.py "$TARGET" "out/$NAME/flash.hex"
