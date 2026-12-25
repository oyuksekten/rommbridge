#!/usr/bin/env bash
# Draws the start-up logo on a PC, for looking at it: startup-sheet.png and startup.gif, which ends in a page that preview.sh made.
# From Git Bash:  bash tests/startup_preview.sh [folder]
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
out=${1:-E:/savebridge-tmp/rb-ui}
if [ -d /c ] && [ "$(df -k /c | awk 'END {print $4}')" -lt $((30 * 1024 * 1024)) ]; then
  echo "less than 30 GB free on C:" >&2
  exit 1
fi
if [ ! -f "$out/home.png" ]; then
  echo "no home.png there: run tests/preview.sh first" >&2
  exit 1
fi
windows_path() { (cd "$1" && { pwd -W 2>/dev/null || pwd; }); }

MSYS_NO_PATHCONV=1 docker run --rm --cpuset-cpus 0-1 --memory 2g --memory-swap 2g --network none \
  -v "$(windows_path "$repo"):/work:ro" -v "$(windows_path "$out"):/out" sb-hosttest:local bash -euc '
cd /work
g++ -std=c++23 -O2 -Wall -Wextra -Werror -Icore/include tests/startup_preview.cpp core/source/startup_mark.cpp -o /tmp/preview
mkdir /tmp/p
convert /out/home.png -resize "1280x720!" -depth 8 /tmp/page.ppm
/tmp/preview /tmp/p /tmp/page.ppm
cd /tmp/p
for row in 0:3 4:7 8:11; do
  convert $(printf "moment-%03d.ppm " $(seq ${row%:*} ${row#*:})) -bordercolor "#303030" -border 8 +append row-${row%:*}.ppm
done
convert row-0.ppm row-4.ppm row-8.ppm -append /out/startup-sheet.png
convert -delay 3 -loop 0 /tmp/p/frame-*.ppm -resize 640x360 -layers optimize /out/startup.gif
ls -l /out/startup-sheet.png /out/startup.gif'
