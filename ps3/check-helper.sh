#!/bin/sh
# Compiles the core files that the menu helper will use for PS3, without exceptions. From Git Bash:  bash ps3/check-helper.sh
set -e
root=$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))
MSYS_NO_PATHCONV=1 docker run --rm --network none -v "$root:/work:ro" sb-ps3dev-sdl sh -ec '
mkdir /tmp/build
cd /tmp/build
make -s -k -j4 -f /work/ps3/Makefile APP=probe helper'
echo "the helper's files compile without exceptions"
