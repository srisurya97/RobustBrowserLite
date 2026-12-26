#!/usr/bin/env bash
# Builds the browser for arm64 into out/: rbl-view, rbl-page, rbl-net, cert.pem. Needs Docker, on an arm64 machine.
# RBL_DEBUG=1: errors of the page part come with names and lines. RBL_TELL=1: a part ended by its lock says which system call it was.
set -euo pipefail
cd "$(dirname "$0")/.."
docker build -q --platform linux/arm64 -t robustbrowserlite-build build >/dev/null
mkdir -p out
docker run --rm --platform linux/arm64 -e RBL_DEBUG="${RBL_DEBUG:-}" -e RBL_TELL="${RBL_TELL:-}" -v "$PWD:/src:ro" -v "$PWD/out:/out" -v robustbrowserlite-work:/work robustbrowserlite-build bash /src/build/inside.sh
