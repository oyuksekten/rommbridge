#!/usr/bin/env bash
# Draws the screens with the real App and Shell on a PC, for looking at them. From Git Bash:  bash tests/preview.sh [folder]
# Each run installs libsdl2-dev from the network, inside its container.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
out=${1:-E:/savebridge-tmp/rb-ui}

if [ -d /c ]; then
  free=$(df -k /c 2>/dev/null | awk 'END {print $4}') || free=
  if ! [[ $free =~ ^[0-9]+$ ]]; then
    echo "the free space on C: can't be read" >&2
    exit 1
  fi
  if [ "$free" -lt $((30 * 1024 * 1024)) ]; then
    echo "less than 30 GB free on C:" >&2
    exit 1
  fi
fi
mkdir -p "$out"
windows_path() { (cd "$1" && { pwd -W 2>/dev/null || pwd; }); }

MSYS_NO_PATHCONV=1 docker run --rm -v "$(windows_path "$repo"):/work:ro" -v "$(windows_path "$out"):/out" sb-hosttest:local bash -euc '
(apt-get update && apt-get install -y --no-install-recommends libsdl2-dev) >/tmp/apt.log 2>&1 || { tail -5 /tmp/apt.log; exit 1; }
cd /work
mkdir /tmp/o
export flags="-std=c++23 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread
  -Icore/include -Ips3/source -Itests -isystem shared/ui -isystem shared/stb -isystem shared/qrcodegen"
gcc -c -O1 shared/qrcodegen/qrcodegen.c -o /tmp/o/qrcodegen.o
ls core/source/*.cpp ps3/source/{shell,layout,covers}.cpp tests/preview.cpp |
  xargs -P "$(nproc)" -I{} sh -c "g++ \$flags -c {} -o /tmp/o/\$(basename {}).o"
# Copied from SaveBridge, so its warnings are not ours to fix.
ls shared/ui/ps/{gfx_sdl,bar_glyph,texture_pixels}.cpp shared/ui/sbui/{widgets,qr,nav}.cpp |
  xargs -P "$(nproc)" -I{} sh -c "g++ \$flags -w -c {} -o /tmp/o/\$(basename {}).o"
g++ $flags /tmp/o/*.o -lSDL2 -lcurl -ljson-c -lz -o /tmp/preview
ASAN_OPTIONS=detect_leaks=0 /tmp/preview /out'
