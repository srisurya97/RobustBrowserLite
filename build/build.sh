#!/usr/bin/env bash
# Builds the browser for arm64 into out/: rbl-view, rbl-page, rbl-net, cert.pem. Needs Docker, on an arm64 machine.
# RBL_DEBUG=1: errors of the page part come with names and lines.
set -euo pipefail
cd "$(dirname "$0")/.."
docker build -q --platform linux/arm64 -t robustbrowserlite-build build >/dev/null
mkdir -p out
docker run --rm --platform linux/arm64 -e RBL_DEBUG="${RBL_DEBUG:-}" -v "$PWD:/src:ro" -v "$PWD/out:/out" -v robustbrowserlite-work:/work robustbrowserlite-build bash /src/build/inside.sh
