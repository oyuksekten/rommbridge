#!/bin/sh
# Builds for the PSP in Docker. From Git Bash:
#   bash psp/build.sh app   RomMBridge: out/ROMMBRIDGE
#   bash psp/build.sh       the download test (docs/psp-download-test.md): out/ROMMBRIDGEPROBE
# Each is a folder that goes into PSP/GAME on the memory stick.
# The app can update itself only when RB_UPDATE_CONFIG names a file with the setting for that, outside this repository: docs/updates.md.
set -e
what=${1:-probe}
case $what in
    app) folder=ROMMBRIDGE target=rommbridge ;;
    probe) folder=ROMMBRIDGEPROBE target=probe ;;
    *) echo "psp/build.sh builds app or probe, not '$what'" >&2; exit 1 ;;
esac
here=$(cd "$(dirname "$0")/.." && pwd)
image=sb-psp:2026.11
if ! docker image inspect "$image" >/dev/null 2>&1; then
    echo "The Docker image $image is missing. SaveBridge for PlayStation builds it (psp/build.sh)." >&2
    exit 1
fi
root=$(cd "$here" && (pwd -W 2>/dev/null || pwd))
mkdir -p "$here/out"
config=
if [ "$what" = app ] && [ "${RB_UPDATE_CONFIG:-}" ]; then
    [ -f "$RB_UPDATE_CONFIG" ] || { echo "RB_UPDATE_CONFIG names no file: $RB_UPDATE_CONFIG" >&2; exit 1; }
    config=$(cd "$(dirname "$RB_UPDATE_CONFIG")" && (pwd -W 2>/dev/null || pwd))/$(basename "$RB_UPDATE_CONFIG")
    case $config in "$root"/*) echo "RB_UPDATE_CONFIG has to be outside the repository." >&2; exit 1 ;; esac
fi
MSYS_NO_PATHCONV=1 docker run --rm --network none --memory 2g -e what="$what" -e folder="$folder" -e target="$target" \
    -v "$root:/work:ro" -v "$root/out:/out" ${config:+-v "$config:/updates.txt:ro"} "$image" sh -ec '
mkdir /tmp/build
cd /tmp/build
if [ -f /updates.txt ]; then sh /work/tools/update_config.sh /updates.txt > rb_updates.hpp; else sh /work/tools/update_config.sh > rb_updates.hpp; fi
set -o pipefail
make -j4 -f "/work/psp/$what.mk" 2>&1 | tee make.log
# The SDK only warns when it could not link the calls into the PSP, and they fail then.
if grep "^Warning" make.log >&2; then echo "The SDK warned, see above." >&2; exit 1; fi
sh /work/tools/psp_imports.sh "$target.elf"
sh /work/tools/psp_imports.sh EBOOT.PBP
if [ "$what" = app ]; then grep -aq "RomMBridge-update-mark" EBOOT.PBP || { echo "the mark for tools/update_feed.py is missing" >&2; exit 1; }; fi
# These come from shared/psp, never from the C library: it has no date, and its random numbers start from the time.
for symbol in time gettimeofday; do grep -qE "^$symbol +shared__psp__source__clock\.o" "$target.map"; done
grep -qE "^getentropy +shared__psp__source__entropy\.o" "$target.map" || { echo "getentropy is the wrong one" >&2; exit 1; }
into=/out/$folder
mkdir -p "$into/assets" "$into/licenses" "$into/data"
cp EBOOT.PBP "$into/"
cp /work/ps3/assets/roots.pem "$into/assets/"
if [ "$what" = app ]; then
    mkdir -p "$into/fonts"
    cp /work/ps3/assets/logo.png "$into/assets/"
    cp /work/shared/fonts/*.ttf "$into/fonts/"
    cp "$target.map" /out/
fi
cp /work/LICENSE /work/THIRD_PARTY_NOTICES.md "$into/"
cp /work/licenses/*.txt "$into/licenses/"
psp-size "$target.elf"
if [ -f /updates.txt ]; then echo "This build updates itself from:"; sed -n "s/^#define RB_UPDATE_\(URL\|CHANNEL\)//p" rb_updates.hpp; fi
ls -l "$into/EBOOT.PBP"'
