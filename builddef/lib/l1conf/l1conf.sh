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
#       The directory `modules`, if there is one, gets the file `build.id`:
#       the build ID of the ELF file, 40 lowercase hexadecimal digits and a
#       newline. The descriptions in it belong to that program, which an
#       update can replace without the image.
#   l1conf.sh hex <readelf> <objcopy> <hex> <elf> <image>
#       The program, and the image at the start of the region.
#
# The outputs are reproducible: the volume serial, the file times and the
# times of the label entry are constants, and the build reads no clock.
# mtools takes the times from the clock, and ignores SOURCE_DATE_EPOCH.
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

# Prints the build ID of the ELF file $1. The line is the same in readelf of
# binutils, which translates its output, and of LLVM.
build_id() {
    local value
    value=$(LC_ALL=C "$READELF" -n "$1" | awk '$1 == "Build" && $2 == "ID:" { print $3 }')
    if ! [[ "$value" =~ ^[0-9a-f]{40}$ ]]; then
        echo "[build error]: Missing build ID in $1" >&2
        exit 1
    fi
    echo "$value"
}

# The volume serial number, and the time of every file and directory: one day
# after the FAT epoch (1980-01-01), a valid date that is obviously not a real
# one. The day of margin keeps the time valid for readers that shift it by a
# time zone. The image depends on the sources only, so builds are reproducible.
SERIAL=4E464C31
FIXED_TIME="1980-01-02 00:00:00 UTC"

# Writes the constant time and date to the label entry that mformat adds to
# the root directory: mformat stamps it with the clock, and has no option to
# set it. The entry is the first of the root directory, which follows the
# reserved sectors and the file allocation tables.
fix_label_times() {
    local image=$1
    local sector_size reserved fats fat_size root
    sector_size=$(od -An -tu2 -j11 -N2 "$image" | tr -d ' ')
    reserved=$(od -An -tu2 -j14 -N2 "$image" | tr -d ' ')
    fats=$(od -An -tu1 -j16 -N1 "$image" | tr -d ' ')
    fat_size=$(od -An -tu2 -j22 -N2 "$image" | tr -d ' ')
    root=$(( (reserved + fats * fat_size) * sector_size ))

    if [ "$(od -An -tx1 -j$(( root + 11 )) -N1 "$image" | tr -d ' ')" != 08 ]; then
        echo "[build error]: Missing label entry in $image" >&2
        exit 1
    fi
    # Creation tenths, time and date; access date; write time and date.
    # Time 00:00:00, date 1980-01-02 (FIXED_TIME).
    printf '\000\000\000\042\000\042\000' |
        dd of="$image" bs=1 seek=$(( root + 13 )) conv=notrunc status=none
    printf '\000\000\042\000' |
        dd of="$image" bs=1 seek=$(( root + 22 )) conv=notrunc status=none
}

# Clears the partition table area (0x1BE to 0x1FD) of the boot sector. mformat
# writes one entry there that spans 1008 sectors, which the disk does not have,
# and has no option to omit it. Linux then reports a partition that extends
# beyond the end of the disk. The boot signature 0x55AA at 0x1FE stays.
clear_partition_entry() {
    head -c 64 /dev/zero |
        dd of="$1" bs=1 seek=446 conv=notrunc status=none
}

# Copies the files and directories $3... into the directory $2 of the image $1,
# the entries of each directory in the order of their names. mcopy -s takes them
# in the order of the host's file system, which differs between builds. So it
# copies only empty directories here: unlike mmd, it keeps their times.
copy_sorted() {
    local image=$1
    local target=$2
    shift 2
    local path
    for path in "$@"; do
        if [ -d "$path" ]; then
            local empty="$image.dir/$(basename "$path")"
            mkdir -p "$empty"
            touch -d "$FIXED_TIME" "$empty"
            TZ=UTC mcopy -i "$image" -s -m "$empty" "$target"
            rm -r "$image.dir"
            (
                shopt -s nullglob dotglob
                LC_ALL=C
                copy_sorted "$image" "$target$(basename "$path")/" "$path"/*
            )
        else
            TZ=UTC mcopy -i "$image" -m "$path" "$target"
        fi
    done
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
    mformat -i "$image.tmp" -v NFL1CONF -N $SERIAL
    clear_partition_entry "$image.tmp"
    fix_label_times "$image.tmp"
    if [ $# -gt 0 ]; then
        # mcopy -m keeps the modification time of the source, so the copies
        # get the constant time before they are copied. The sources stay
        # untouched.
        local stage="$image.stage"
        rm -rf "$stage"
        mkdir -p "$stage"
        trap 'rm -rf "$stage" "$image.tmp.dir"' EXIT
        local file
        for file in "$@"; do
            cp -R "$file" "$stage/"
        done
        if [ -d "$stage/modules" ]; then
            local id
            id=$(build_id "$elf")
            echo "$id" > "$stage/modules/build.id"
        fi
        find "$stage" -exec touch -h -d "$FIXED_TIME" {} +
        for file in "$@"; do
            copy_sorted "$image.tmp" ::/ "$stage/$(basename "$file")"
        done
        rm -rf "$stage"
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
