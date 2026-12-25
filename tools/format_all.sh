#!/bin/bash

# Formats the first-party C sources and headers under src/ with clang-format,
# using .clang-format of the repository root.
#
# Usage: tools/format_all.sh [--check]
#
# --check  Formats nothing; prints each difference and exits with 1 if a file
#          is not formatted.

cd "$(dirname "$0")/.." || exit 1

case "$1" in
    "")
        flags=(-i)
        ;;
    --check)
        flags=(--dry-run --Werror)
        ;;
    *)
        echo "[usage error]: Unknown argument $1, expected --check" >&2
        exit 2
        ;;
esac

# Vendor code is outside src/; src/vendor/ would be skipped as well
find src -name '*.[ch]' -not -path 'src/vendor/*' -print0 | xargs -0 clang-format "${flags[@]}"
