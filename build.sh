#!/bin/bash

# Full build: configure, build the default targets and the driver
# tests of the boards, and run the unit tests.
#
# Exits with 0 if everything built and no test failed, 1 otherwise. Arguments
# are passed on to pb, as with ./configure.sh.

cd "$(dirname "$0")"

TEST_REPORT=test_report.log

status=0

./configure.sh -A driver_tests=1 "$@" || exit 1

# Remove the old report, so a broken build can't be mistaken for passed tests
rm -f "$TEST_REPORT"

# Build all targets and run the tests. Keep going on failure, to still get the
# test report.
ninja -k 0 || status=1

if [ -f "$TEST_REPORT" ]; then
  cat "$TEST_REPORT"
  if grep -q "FAIL" "$TEST_REPORT"; then
    status=1
  fi
else
  echo "[test error]: Missing $TEST_REPORT, tests not run" >&2
  status=1
fi

exit $status
