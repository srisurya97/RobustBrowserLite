#!/usr/bin/env bash
# The browser on this computer: open http://localhost:8790 and use it with the mouse. Ctrl+C ends it.
cd "$(dirname "$0")/.." && [ -x out/rbl-view ] || { echo "build it first: build/build.sh"; exit 1; }
echo "http://localhost:8790"
exec docker run --rm --init -i --platform linux/arm64 -p 127.0.0.1:8790:8790 -v "$PWD:/src:ro" robustbrowserlite-build python3 -I /src/tools/host.py window
