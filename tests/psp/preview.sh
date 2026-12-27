#!/usr/bin/env bash
# Draws the PSP's pages with the real App and Shell on a PC, for looking at them.  From Git Bash:  bash tests/psp/preview.sh [folder]
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
out=${1:-$repo/out/psp-preview}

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
rm -f "$out"/[0-9][0-9]-*.png "$out"/[0-9][0-9][0-9]-*.png "$out/all.png"
windows_path() { (cd "$1" && { pwd -W 2>/dev/null || pwd; }); }

MSYS_NO_PATHCONV=1 docker run --rm --memory 2g -v "$(windows_path "$repo"):/work:ro" -v "$(windows_path "$out"):/out" sb-hosttest:local bash -euc '
cd /work
mkdir /tmp/o
export flags="-std=c++23 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread -DRB_PSP
  -Icore/include -Ipsp/source -Itests -Ishared -isystem shared/ui -isystem shared/stb -isystem shared/qrcodegen"
gcc -c -O1 -w shared/qrcodegen/qrcodegen.c -o /tmp/o/qrcodegen.o
for file in monocypher monocypher-ed25519; do gcc -c -O1 -w shared/updates/monocypher/$file.c -o /tmp/o/$file.o; done
ls core/source/*.cpp shared/updates/feed.cpp shared/ui/sbui/nav.cpp psp/source/{canvas,glyphs,layout,pictures,shell}.cpp tests/psp/preview.cpp |
  xargs -P 3 -I{} sh -c "g++ \$flags -c {} -o /tmp/o/\$(basename {}).o"
g++ $flags /tmp/o/*.o -lcurl -ljson-c -lz -o /tmp/preview
/tmp/preview /out'
