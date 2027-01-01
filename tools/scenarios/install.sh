#!/bin/bash -e

# Installs behave, which runs the test scenarios of scenarios/, into
# assets/scenarios/ and nowhere else. Needs python3 with venv, and the network.
#
# Only for the scenarios: without it, the firmware builds, and the report of
# the requirements shows them as not run. Run ./configure.sh afterwards, which
# finds the installation.

cd "$(dirname "$0")/../.."

dir=assets/scenarios
rm -rf "$dir/venv"
mkdir -p "$dir"

# Packages of the user are not visible in the environment
unset PYTHONPATH
python3 -m venv "$dir/venv"
"$dir/venv/bin/pip" install --quiet --disable-pip-version-check --no-deps --only-binary :all: --require-hashes \
    -r tools/scenarios/requirements.txt
