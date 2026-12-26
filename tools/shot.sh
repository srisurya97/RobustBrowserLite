#!/usr/bin/env bash
# A picture of a page: tools/shot.sh <out.png> <address> [word ...]     (the words: tools/host.py)
cd "$(dirname "$0")/.." && O=$(cd "$(dirname "$1")" && pwd)/$(basename "$1") && shift
exec docker run --rm --init --platform linux/arm64 -v "$PWD:/src:ro" -v "$(dirname "$O"):/shots" robustbrowserlite-build python3 -I /src/tools/host.py shot "/shots/$(basename "$O")" "$@"
