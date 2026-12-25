#!/usr/bin/env bash
# Draws the PSP's start-up logo on a PC, for looking at it: startup-sheet.png and startup.gif, both at twice the size.
# From Git Bash:  bash tests/psp/startup_preview.sh [folder]
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
out=${1:-E:/savebridge-tmp/rb-psp/startup}
if [ -d /c ] && [ "$(df -k /c | awk 'END {print $4}')" -lt $((30 * 1024 * 1024)) ]; then
  echo "less than 30 GB free on C:" >&2
  exit 1
fi
mkdir -p "$out"
windows_path() { (cd "$1" && { pwd -W 2>/dev/null || pwd; }); }

MSYS_NO_PATHCONV=1 docker run --rm --memory 2g --network none -v "$(windows_path "$repo"):/work:ro" -v "$(windows_path "$out"):/out" \
  sb-hosttest:local bash -euc '
cd /work
mkdir /tmp/o /tmp/p
export flags="-std=c++23 -O2 -Wall -Wextra -Werror -pthread -DRB_PSP
  -Icore/include -Ipsp/source -Itests -isystem shared/ui -isystem shared/stb -isystem shared/qrcodegen"
gcc -c -O1 -w shared/qrcodegen/qrcodegen.c -o /tmp/o/qrcodegen.o
ls core/source/*.cpp shared/ui/sbui/nav.cpp psp/source/{canvas,glyphs,layout,pictures,shell}.cpp tests/psp/startup_preview.cpp |
  xargs -P 3 -I{} sh -c "g++ \$flags -c {} -o /tmp/o/\$(basename {}).o"
g++ $flags /tmp/o/*.o -lcurl -ljson-c -lz -o /tmp/preview
/tmp/preview /tmp/p
cd /tmp/p
# The logo after 0.1 to 1.2 seconds, then the fade.
i=0
echo $(printf "logo-%03d.ppm " 6 12 18 27 36 42 48 54 60 66 72) $(printf "fade-%03d.ppm " 0 4 8 10 15) | xargs -n 4 > rows
while read -r row; do
  convert $row -filter point -resize 200% -bordercolor "#808080" -border 4 +append row-$((++i)).png
done < rows
convert $(ls -v row-*.png) -append /out/startup-sheet.png
convert -delay 2 -loop 0 logo-*.ppm fade-*.ppm -filter point -resize 200% -layers optimize /out/startup.gif
if [ -d /out/frames ]; then cp *.ppm /out/frames/; fi
ls -l /out/startup-sheet.png /out/startup.gif'
