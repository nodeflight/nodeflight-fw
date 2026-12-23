#!/bin/bash -xe

DEPLOYMENT=$1
DEPLOYMENT_BUILD=build/deployments/$(basename $DEPLOYMENT)

mkdir -p $DEPLOYMENT_BUILD

source tools/atfe.sh
source $DEPLOYMENT/hwinfo.cfg

ELF_FILE=out/$TARGET/nodeflight.elf

./configure.sh
ninja $ELF_FILE

L1CONF_ADDR_START=$( \
    $ATFE_DIR/bin/llvm-readelf -s $ELF_FILE | \
    sed -n -E 's/^.*: ([0-9a-f]+) .*__l1conf_start.*$/\1/p'
)
L1CONF_ADDR_END=$( \
    $ATFE_DIR/bin/llvm-readelf -s $ELF_FILE | \
    sed -n -E 's/^.*: ([0-9a-f]+) .*__l1conf_end.*$/\1/p'
)
L1CONF_SIZE=$(( 16#$L1CONF_ADDR_END - 16#$L1CONF_ADDR_START ))

if [ $L1CONF_SIZE -gt 1000000 ]; then
    echo "L1CONF_SIZE is unreasonable big - ${L1CONF_SIZE} bytes" >&2
    exit 1
fi

L1CONF_IMG=$DEPLOYMENT_BUILD/l1conf.img

./tools/dir2exfat.sh $L1CONF_SIZE NFL1CONF $DEPLOYMENT $L1CONF_IMG

$ATFE_DIR/bin/llvm-objcopy -O ihex $ELF_FILE \
    $DEPLOYMENT_BUILD/prog.hex
$ATFE_DIR/bin/llvm-objcopy -I binary -O ihex \
    --change-section-address .data+0x$L1CONF_ADDR_START \
    $L1CONF_IMG $DEPLOYMENT_BUILD/l1conf.hex

# Connect under reset: the flash loader of st-flash faults on the STM32F746 when
# the firmware is running.
# TODO: is it possible to use one single write?
st-flash ${ST_SERIAL:+--serial $ST_SERIAL} --connect-under-reset --reset --format ihex write $DEPLOYMENT_BUILD/prog.hex
st-flash ${ST_SERIAL:+--serial $ST_SERIAL} --connect-under-reset --reset --format ihex write $DEPLOYMENT_BUILD/l1conf.hex
