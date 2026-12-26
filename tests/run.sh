#!/usr/bin/env bash
# The tests, in the build container: tests/run.sh     (build/build.sh first)
cd "$(dirname "$0")/.." && exec docker run --rm --init --platform linux/arm64 -v "$PWD:/src:ro" robustbrowserlite-build python3 -I /src/tests/tests.py
