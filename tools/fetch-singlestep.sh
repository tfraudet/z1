#!/usr/bin/env bash
# Downloads the SingleStepTests V20 suite (~850 MB, MIT licence) used to validate the CPU core.
# The data is git-ignored and never committed.
set -euo pipefail
cd "$(dirname "$0")/.."
DEST=third_party/SingleStepTests/v20
if [[ -d "$DEST/v1_native" ]]; then
    echo "Already present: $DEST"
    exit 0
fi
mkdir -p third_party/SingleStepTests
git clone --depth 1 https://github.com/SingleStepTests/v20.git "$DEST"
