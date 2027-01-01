# The git commit of a build, sourced by configure.sh, and by tools/board_run.py
# for the results of tests on boards.

# Prints the commit of the work tree $1, with `-dirty` for uncommitted changes.
# Untracked files do not count, so build outputs and notes stay out of it.
work_tree_commit() {
    local commit
    if commit=$(git -C "$1" rev-parse HEAD 2>/dev/null); then
        if [ -n "$(git -C "$1" status --porcelain --untracked-files=no)" ]; then
            commit="$commit-dirty"
        fi
    else
        commit=unknown
    fi
    echo "$commit"
}

# Prints the time of the commit that the work tree $1 is on, in UTC, as
# `2026-12-31T22:32:28Z`. Prints an empty line without one.
work_tree_commit_time() {
    TZ=UTC0 git -C "$1" show -s --no-show-signature --date=format-local:%Y-%m-%dT%H:%M:%SZ --format=%cd HEAD 2>/dev/null || echo
}
