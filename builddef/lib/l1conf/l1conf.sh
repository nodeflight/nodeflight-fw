#!/bin/bash
# NodeFlight - platform for embedded control systems
# Copyright (C) Max Sikström
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

# Makes the image of the internal disk (l1conf), or the Intel HEX file that
# flashes the program and the image together. The region of the image,
# __l1conf_start to __l1conf_end, is read from the ELF file of the program:
# the linker script of the target is the only place that sets its address
# and size.
#
#   l1conf.sh image <readelf> <image> <elf> [<file or directory>...]
#       A FAT file system labelled NFL1CONF, the size of the region, with
#       each file copied to its root and each directory copied recursively.
#   l1conf.sh hex <readelf> <objcopy> <hex> <elf> <image>
#       The program, and the image at the start of the region.
#
# Each output is written to a temporary file first and renamed when done, so
# a failed run leaves no output that ninja takes as up to date.

set -e -o pipefail

usage() {
    echo "[usage error]: Expected $0 image <readelf> <image> <elf> [<file>...]" \
        "or $0 hex <readelf> <objcopy> <hex> <elf> <image>" >&2
    exit 1
}

# Prints the value of the symbol $2 of the ELF file $1, in hexadecimal
symbol() {
    local value
    value=$("$READELF" -sW "$1" | awk -v name="$2" '$8 == name { print $2; exit }')
    if [ -z "$value" ]; then
        echo "[build error]: Missing symbol $2 in $1" >&2
        exit 1
    fi
    echo "$value"
}

cmd_image() {
    local image=$1
    local elf=$2
    shift 2

    local start end size
    start=$(symbol "$elf" __l1conf_start)
    end=$(symbol "$elf" __l1conf_end)
    size=$(( 16#$end - 16#$start ))
    if [ $size -le 0 ]; then
        echo "[build error]: Invalid l1conf region in $elf, size $size" >&2
        exit 1
    fi

    rm -f "$image.tmp"
    fallocate -l $size "$image.tmp"
    mformat -i "$image.tmp" -v NFL1CONF
    if [ $# -gt 0 ]; then
        mcopy -i "$image.tmp" -s "$@" ::
    fi
    mv "$image.tmp" "$image"
}

cmd_hex() {
    local objcopy=$1
    local hex=$2
    local elf=$3
    local image=$4

    local start
    start=$(symbol "$elf" __l1conf_start)

    "$objcopy" -O ihex "$elf" "$hex.prog.tmp"
    "$objcopy" -I binary -O ihex --change-section-address ".data+0x$start" \
        "$image" "$hex.image.tmp"
    # A reader stops at the end-of-file record, so the one of the program
    # goes and the one of the image ends the file
    grep -v '^:00000001FF' "$hex.prog.tmp" > "$hex.tmp"
    cat "$hex.image.tmp" >> "$hex.tmp"
    rm "$hex.prog.tmp" "$hex.image.tmp"
    mv "$hex.tmp" "$hex"
}

case "$1" in
    image)
        [ $# -ge 4 ] || usage
        READELF=$2
        shift 2
        cmd_image "$@"
        ;;
    hex)
        [ $# -eq 6 ] || usage
        READELF=$2
        shift 2
        cmd_hex "$@"
        ;;
    *)
        usage
        ;;
esac
