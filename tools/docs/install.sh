#!/bin/bash -e

# Installs what the documentation site is built with, into assets/docs/ and
# nowhere else: ProperDocs in a virtual environment, and Mermaid, which draws
# the diagrams in the browser. Needs python3 with venv, and the network.
#
# Only for the site: the firmware builds without it. Run ./configure.sh
# afterwards, which finds the installation.

cd "$(dirname "$0")/../.."

MERMAID_VERSION=11.4.1
MERMAID_SHA256=a43bc1afd446f9c4cc66ac5dd45d02e8d65e26fc5344ec0ef787f88d6ddb6f9e
MERMAID_URL=https://cdn.jsdelivr.net/npm/mermaid@$MERMAID_VERSION/dist/mermaid.min.js

dir=assets/docs
mkdir -p "$dir"

# properdocs appears last: configure.sh looks for it
rm -rf "$dir/venv"

curl -fsSL "$MERMAID_URL" -o "$dir/mermaid.min.js.tmp"
if ! echo "$MERMAID_SHA256  $dir/mermaid.min.js.tmp" | sha256sum -c --status; then
    rm -f "$dir/mermaid.min.js.tmp"
    echo "[docs error]: Checksum mismatch of mermaid.min.js" >&2
    exit 1
fi
mv "$dir/mermaid.min.js.tmp" "$dir/mermaid.min.js"

# Packages of the user are not visible in the environment
unset PYTHONPATH
python3 -m venv "$dir/venv"
"$dir/venv/bin/pip" install --quiet --disable-pip-version-check --require-hashes -r tools/docs/requirements.txt
