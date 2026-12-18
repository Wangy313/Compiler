#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
for name in ${!SYSY_@}; do unset "$name"; done
make -j"${JOBS:-4}" BUILD_DIR="$PWD/build/ci" test
