#!/bin/bash -e

# Generates build.ninja, and compile_commands.json for the editors. Arguments
# are passed on to pb.

cd "$(dirname "$0")"

source tools/atfe.sh

# Downloads the archive $2 from $1 unless a file with the checksum $3 is
# there, then unpacks it into $4 unless the directory $5 it holds exists.
# The test is on the directory: a deleted directory with a kept archive
# unpacks again. An archive that unpacks partially is removed with its
# directory, so the next run starts over.
download_verified() {
    local url="$1"
    local file="$2"
    local expected_sha256="$3"
    local extract_dir="$4"
    local unpacked_dir="$5"

    if [[ -z "$url" || -z "$file" || -z "$expected_sha256" || -z "$unpacked_dir" ]]; then
        echo "Usage: download_verified <url> <output_file> <expected_sha256> <extract_dir> <unpacked_dir>" >&2
        return 1
    fi

    if [[ ! -f "$file" ]] || ! echo "$expected_sha256  $file" | sha256sum -c --status; then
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
    fi

    if [[ ! -d "$unpacked_dir" ]]; then
        echo "Unpacking '$file'." >&2
        if ! tar -xJ -f "$file" -C "$extract_dir"; then
            rm -rf "$unpacked_dir"
            echo "Error: Unpacking '$file' failed." >&2
            return 1
        fi
    fi
}

mkdir -p assets
download_verified \
    "$ATFE_URL" \
    "$ATFE_DIR.tar.xz" \
    "$ATFE_SHA256" \
    assets/ \
    "$ATFE_DIR"

# The commit of the work tree and its time, arguments of the build: the build
# itself reads no git state (docs/identity.md)
source tools/commit.sh
commit=$(work_tree_commit .)
commit_time=$(work_tree_commit_time .)

# The results of tests on boards, see tools/board_run.py. It has to exist for
# ninja to notice the first one
mkdir -p board_results

# The documentation site needs an installation of its own. Without it, the
# build has no target `site`.
docs_args=()
if [[ -x assets/docs/venv/bin/properdocs && -f assets/docs/mermaid.min.js ]]; then
    docs_args=(-P properdocs=assets/docs/venv/bin/properdocs -P mermaid=assets/docs/mermaid.min.js)
fi

# behave needs an installation of its own as well. Without it, the scenarios of
# scenarios/ are not run.
behave_args=()
if [[ -x assets/scenarios/venv/bin/behave ]]; then
    behave_args=(-P behave=assets/scenarios/venv/bin/behave)
fi

# Where this directory and the toolchain are, which the compilers leave out of
# the debug information (docs/identity.md). clang finds its headers through the
# path without symbolic links.
pb "${docs_args[@]}" "${behave_args[@]}" -P arm_clang="$ATFE_DIR" -A commit="$commit" \
    -A commit_time="$commit_time" -A root_path="$PWD" -A arm_clang_path="$(realpath "$ATFE_DIR")" "$@"
ninja -t compdb > compile_commands.json
