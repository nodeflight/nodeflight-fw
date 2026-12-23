#!/bin/bash -e

# Generates build.ninja, and compile_commands.json for the editors. Arguments
# are passed on to pb.

cd "$(dirname "$0")"

source tools/atfe.sh

download_verified() {
    local url="$1"
    local file="$2"
    local expected_sha256="$3"
    local extract_dir="$4"

    if [[ -z "$url" || -z "$file" || -z "$expected_sha256" ]]; then
        echo "Usage: download_verified <url> <output_file> <expected_sha256>" >&2
        return 1
    fi

    if [[ -f "$file" ]] && echo "$expected_sha256  $file" | sha256sum -c --status; then
        #echo "File '$file' already exists and checksum matches." >&2
        return 0
    fi

    echo "Downloading '$file'..."
    if ! curl -fL "$url" -o "$file"; then
        echo "Error: Download failed for '$url'." >&2
        return 1
    fi

    if ! echo "$expected_sha256  $file" | sha256sum -c --status; then
        echo "Error: Checksum mismatch for '$file'. Removing corrupted file." >&2
        rm -f "$file"
        return 1
    fi

    echo "Unpacking '$file'." >&2
    tar -xJ -f "$file" -C "$extract_dir"
    echo "Successfully downloaded and verified '$file'." >&2
}

mkdir -p assets
download_verified \
    "$ATFE_URL" \
    "$ATFE_DIR.tar.xz" \
    "$ATFE_SHA256" \
    assets/

# The commit of the work tree, an argument of the build: the build itself
# reads no git state (docs/identity.md). Untracked files do not make it dirty,
# so build outputs and notes stay out of it.
if commit=$(git rev-parse HEAD 2>/dev/null); then
    if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
        commit="$commit-dirty"
    fi
else
    commit=unknown
fi

pb -P arm_clang="$ATFE_DIR" -A commit="$commit" "$@"
ninja -t compdb > compile_commands.json
