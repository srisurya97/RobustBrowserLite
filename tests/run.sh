#!/usr/bin/env bash
# The tests, in the build container: tests/run.sh     (build/build.sh first)
LOCK="--cap-add SYS_ADMIN --cap-add SYS_PTRACE --security-opt seccomp=unconfined --security-opt apparmor=unconfined"   # the parts lock themselves in: Docker must let them; SYS_PTRACE: to look at them
cd "$(dirname "$0")/.." && exec docker run $LOCK --rm --init --add-host www.google.test:127.0.0.1 --platform linux/arm64 -v "$PWD:/src:ro" robustbrowserlite-build python3 -I /src/tests/tests.py
